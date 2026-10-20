#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "riscv.h"
#include "spinlock.h"
#include "proc.h"
#include "defs.h"
#include "elf.h"

static int loadseg(pde_t *, uint64, struct inode *, uint, uint);
static void reloc_data(struct inode *, struct elfhdr *, pagetable_t, uint64,
                       uint64, uint64);

// map ELF permissions to PTE permission bits.
int
flags2perm(int flags)
{
  int perm = 0;
  if (flags & 0x1)
    perm = PTE_X;
  if (flags & 0x2)
    perm |= PTE_W;
  return perm;
}

//
// the implementation of the exec() system call
//
int
kexec(char *path, char **argv)
{
  char *s, *last;
  int i, off;
  uint64 argc, sz = 0, sp, ustack[MAXARG], stackbase;
  struct elfhdr elf;
  struct inode *ip;
  struct proghdr ph;
  pagetable_t pagetable = 0, oldpagetable;
  struct proc *p = myproc();
  uint64 old_heapbase = p->heapbase;
  uint64 old_heaptop = p->heaptop;
  uint64 old_heapbytes = p->heapbytes;
  uint64 old_ringlo = p->ringlo;
  uint64 old_ringhi = p->ringhi;
  int cyclic = 0;

  begin_op();

  // Open the executable file.
  if ((ip = namei(path)) == 0) {
    end_op();
    return -1;
  }
  ilock(ip);

  // Read the ELF header.
  if (readi(ip, 0, (uint64)&elf, 0, sizeof(elf)) != sizeof(elf))
    goto bad;

  // Is this really an ELF file?
  if (elf.magic != ELF_MAGIC)
    goto bad;

  if ((pagetable = proc_pagetable(p)) == 0)
    goto bad;

  uint64 load_bias = 0;
  uint64 stack_gap = 0;
#if RANDOMIZE_VA_SPACE
  aslr_refresh();
  if (aslr_active()) {
    acquire(&tickslock);
    rand_init(ticks ^ ((unsigned long)p->pid << 16) ^ 0x9e3779b97f4a7c15UL);
    release(&tickslock);
    cyclic = aslr_cyclic();
    stack_gap = rand_below(ASLR_STACK_GAP_MAX_PAGES) * PGSIZE;
    if (!cyclic) {
      load_bias = rand_below(ASLR_LOAD_BIAS_MAX_PAGES) * PGSIZE;
    } else {
      // Image stays contiguous. Leave a free page at ring_lo so heap wrap
      // via % lands before the image, and a free page after the stack so
      // the first sbrk is still above the program.
      uint64 img_hi = 0;
      for (i = 0, off = elf.phoff; i < elf.phnum; i++, off += sizeof(ph)) {
        if (readi(ip, 0, (uint64)&ph, off, sizeof(ph)) != sizeof(ph))
          goto bad;
        if (ph.type != ELF_PROG_LOAD)
          continue;
        if (ph.memsz < ph.filesz)
          goto bad;
        if (ph.vaddr % PGSIZE != 0)
          goto bad;
        if (ph.vaddr + ph.memsz < ph.vaddr)
          goto bad;
        if (ph.vaddr + ph.memsz > img_hi)
          img_hi = ph.vaddr + ph.memsz;
      }
      uint64 img_pages = PGROUNDUP(img_hi);
      uint64 stack_need = (uint64)(USERSTACK + 1) * PGSIZE;
      uint64 reserve = 2 * PGSIZE;
      uint64 min_need = img_pages + stack_need + reserve;
      if (min_need >= aslr_ring_len())
        goto bad;
      if (stack_gap > aslr_ring_len() - min_need)
        stack_gap = aslr_ring_len() - min_need;
      uint64 slack = aslr_ring_len() - min_need - stack_gap;
      load_bias =
        aslr_ring_lo() + PGSIZE + rand_below(slack / PGSIZE + 1) * PGSIZE;
    }
  }
#endif

  // Load program into memory.
  for (i = 0, off = elf.phoff; i < elf.phnum; i++, off += sizeof(ph)) {
    if (readi(ip, 0, (uint64)&ph, off, sizeof(ph)) != sizeof(ph))
      goto bad;
    if (ph.type != ELF_PROG_LOAD)
      continue;
    if (ph.memsz < ph.filesz)
      goto bad;
    if (ph.vaddr % PGSIZE != 0)
      goto bad;
    if (ph.vaddr + ph.memsz < ph.vaddr)
      goto bad;
    uint64 sz1;
    uint64 va = ph.vaddr + load_bias;
    if (va + ph.memsz < va)
      goto bad;
#if RANDOMIZE_VA_SPACE
    if ((sz1 = uvmalloc(pagetable, PGROUNDUP(va), va + ph.memsz,
                        flags2perm(ph.flags))) == 0)
      goto bad;
    if (sz1 > sz)
      sz = sz1;
#else
    if ((sz1 = uvmalloc(pagetable, sz, ph.vaddr + ph.memsz,
                        flags2perm(ph.flags))) == 0)
      goto bad;
    sz = sz1;
#endif
    if (loadseg(pagetable, va, ip, ph.off, ph.filesz) < 0)
      goto bad;
#if RANDOMIZE_VA_SPACE
    if (load_bias != 0 && (ph.flags & ELF_PROG_FLAG_WRITE))
      reloc_data(ip, &elf, pagetable, va, ph.filesz, load_bias);
#endif
  }
  iunlockput(ip);
  end_op();
  ip = 0;

  p = myproc();
  uint64 oldsz = p->sz;

  // Allocate stack pages.
  uint64 sz1;
  uint64 stack_lo;
  sz = PGROUNDUP(sz);
#if RANDOMIZE_VA_SPACE
  stack_lo = sz + stack_gap;
  if (stack_lo + (USERSTACK + 1) * PGSIZE > TRAPFRAME)
    goto bad;
#else
  stack_lo = sz;
#endif
  if ((sz1 = uvmalloc(pagetable, stack_lo, stack_lo + (USERSTACK + 1) * PGSIZE,
                      PTE_W)) == 0)
    goto bad;
  sz = sz1;
  uvmclear(pagetable, stack_lo);
  sp = sz;
  stackbase = sp - USERSTACK * PGSIZE;
#if RANDOMIZE_VA_SPACE
  // New address space: don't use parent's heapbase during copyout/vmfault.
  if (cyclic) {
    p->ringlo = aslr_ring_lo();
    p->ringhi = aslr_ring_hi();
    p->heapbase = sz;
    p->heaptop = sz;
    p->heapbytes = 0;
    if (p->heaptop >= p->ringhi)
      p->heaptop = p->ringlo;
  } else {
    p->heapbase = stack_lo;
    p->ringlo = 0;
    p->ringhi = 0;
    p->heaptop = 0;
    p->heapbytes = 0;
  }
#endif

  // Copy argument strings into new stack, remember their
  // addresses in ustack[].
  for (argc = 0; argv[argc]; argc++) {
    uint64 narg = strlen(argv[argc]) + 1;
    sp -= narg;
    sp -= sp % 16; // riscv sp must be 16-byte aligned
    if (sp < stackbase)
      goto bad;
    if (copyout(pagetable, sz, sp, argv[argc], narg) < 0)
      goto bad;
    ustack[argc] = sp;
  }
  ustack[argc] = 0;

  // push a copy of ustack[], the array of argv[] pointers.
  {
    uint64 narg = (argc + 1) * sizeof(uint64);
    sp -= narg;
    sp -= sp % 16;
    if (sp < stackbase)
      goto bad;
  }
  if (copyout(pagetable, sz, sp, (char *)ustack, (argc + 1) * sizeof(uint64)) <
      0)
    goto bad;

  // a0 and a1 contain arguments to user main(argc, argv)
  // argc is returned via the system call return
  // value, which goes in a0.
  p->trapframe->a1 = sp;

  // Save program name for debugging.
  for (last = s = path; *s; s++)
    if (*s == '/')
      last = s + 1;
  safestrcpy(p->name, last, sizeof(p->name));

#if RANDOMIZE_VA_SPACE && ASLR_DEBUG
  printk("exec %s: aslr=%d cyclic=%d load_bias=%p stack_lo=%p sp=%p\n", p->name,
         aslr_mode(), cyclic, load_bias, stack_lo, sp);
#endif

  // Commit to the user image.
  oldpagetable = p->pagetable;
  p->pagetable = pagetable;
  p->sz = sz;
  if (!cyclic)
    p->heapbase = sz;
  p->trapframe->epc = elf.entry + load_bias;
  p->trapframe->sp = sp; // initial stack pointer
  {
    uint64 old_free = oldsz;
    if (old_ringlo && old_ringhi > old_free)
      old_free = old_ringhi;
    proc_freepagetable(oldpagetable, old_free);
  }

  return argc; // this ends up in a0, the first argument to main(argc, argv)

bad:
  p->heapbase = old_heapbase;
  p->heaptop = old_heaptop;
  p->heapbytes = old_heapbytes;
  p->ringlo = old_ringlo;
  p->ringhi = old_ringhi;
  if (pagetable) {
    uint64 new_free = sz;
    if (cyclic && aslr_ring_hi() > new_free)
      new_free = aslr_ring_hi();
    proc_freepagetable(pagetable, new_free);
  }
  if (ip) {
    iunlockput(ip);
    end_op();
  }
  return -1;
}

// Load an ELF program segment into pagetable at virtual address va.
// va must be page-aligned
// and the pages from va to va+sz must already be mapped.
// Returns 0 on success, -1 on failure.
static int
loadseg(pagetable_t pagetable, uint64 va, struct inode *ip, uint offset,
        uint sz)
{
  uint i, n;
  uint64 pa;

  for (i = 0; i < sz; i += PGSIZE) {
    pa = walkaddr(pagetable, va + i);
    if (pa == 0)
      panic("loadseg: address should exist");
    if (sz - i < PGSIZE)
      n = sz - i;
    else
      n = PGSIZE;
    if (readi(ip, 0, (uint64)pa, offset + i, n) != n)
      return -1;
  }

  return 0;
}

#define MAX_RELOC_FUNCS 512

static uint64 reloc_funcs[MAX_RELOC_FUNCS];

static int
is_func_addr(uint64 v, uint64 *funcs, int nfunc)
{
  for (int i = 0; i < nfunc; i++) {
    if (funcs[i] == v)
      return 1;
  }
  return 0;
}

static int
in_range(uint64 v, uint64 lo, uint64 hi)
{
  return v >= lo && v < hi;
}

// Non-PIE programs keep absolute addresses in .data; add load_bias.
static void
reloc_data(struct inode *ip, struct elfhdr *elf, pagetable_t pagetable,
           uint64 va, uint64 filesz, uint64 load_bias)
{
  struct elfshdr sh;
  int nfunc = 0;
  uint64 rodata_lo = 0, rodata_hi = 0;
  uint64 sym_off = 0, sym_sz = 0, sym_entsz = 0;
  int have_symtab = 0;

  for (int i = 0; i < elf->shnum; i++) {
    if (readi(ip, 0, (uint64)&sh, elf->shoff + i * sizeof(sh), sizeof(sh)) !=
        sizeof(sh))
      return;
    if (sh.type == ELF_SHT_SYMTAB) {
      sym_off = sh.offset;
      sym_sz = sh.size;
      sym_entsz = sh.entsize;
      have_symtab = 1;
    }
    // all r-- PROGBITS (.rodata and .eh_frame), not just the last one
    if (sh.type == ELF_SHT_PROGBITS && sh.addr > 0 &&
        (sh.flags & ELF_SHF_ALLOC) && !(sh.flags & ELF_SHF_WRITE) &&
        !(sh.flags & ELF_SHF_EXECINSTR) && sh.size > 0) {
      uint64 lo = sh.addr, hi = sh.addr + sh.size;
      if (rodata_hi == 0 || lo < rodata_lo)
        rodata_lo = lo;
      if (hi > rodata_hi)
        rodata_hi = hi;
    }
  }

  if (have_symtab && sym_entsz == sizeof(struct elfsym)) {
    for (uint64 off = 0; off + sizeof(struct elfsym) <= sym_sz;
         off += sizeof(struct elfsym)) {
      struct elfsym sym;
      if (readi(ip, 0, (uint64)&sym, sym_off + off, sizeof(sym)) != sizeof(sym))
        break;
      if (ELF_STT_FUNC_MASK(sym.st_info) == ELF_STT_FUNC &&
          nfunc < MAX_RELOC_FUNCS)
        reloc_funcs[nfunc++] = sym.st_value;
    }
  }

  for (uint64 off = 0; off + sizeof(uint64) <= filesz; off += sizeof(uint64)) {
    uint64 a = va + off;
    uint64 pa0 = walkaddr(pagetable, a);
    if (pa0 == 0)
      continue;
    uint64 *p = (uint64 *)(pa0 + (a - PGROUNDDOWN(a)));
    uint64 v;
    memmove(&v, p, sizeof(v));
    int fix = 0;

    if (v != 0) {
      if (is_func_addr(v, reloc_funcs, nfunc))
        fix = 1;
      else if (rodata_hi > rodata_lo && in_range(v, rodata_lo, rodata_hi))
        fix = 1;
    } else if (off + 16 <= filesz) {
      uint64 a1 = a + 8;
      uint64 pa1 = walkaddr(pagetable, a1);
      if (pa1) {
        uint64 *sp = (uint64 *)(pa1 + (a1 - PGROUNDDOWN(a1)));
        uint64 s;
        memmove(&s, sp, sizeof(s));
        if (rodata_hi > rodata_lo && in_range(s, rodata_lo, rodata_hi))
          fix = 1;
      }
    }

    if (fix) {
      v += load_bias;
      memmove(p, &v, sizeof(v));
    }
  }
}
