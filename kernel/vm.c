#include "param.h"
#include "types.h"
#include "memlayout.h"
#include "elf.h"
#include "riscv.h"
#include "defs.h"
#include "spinlock.h"
#include "proc.h"
#include "fs.h"

/*
 * the kernel's page table.
 */
pagetable_t kernel_pagetable;

extern char etext[]; // kernel.ld sets this to end of kernel code.

extern char trampoline[]; // trampoline.S

// Make a direct-map page table for the kernel.
pagetable_t
kvmmake(void)
{
  pagetable_t kpgtbl;

  kpgtbl = (pagetable_t)kalloc();
  memset(kpgtbl, 0, PGSIZE);

  // uart registers
  kvmmap(kpgtbl, UART0, UART0, PGSIZE, PTE_R | PTE_W);

  // virtio mmio disk interface
  kvmmap(kpgtbl, VIRTIO0, VIRTIO0, PGSIZE, PTE_R | PTE_W);

  // PLIC
  kvmmap(kpgtbl, PLIC, PLIC, 0x4000000, PTE_R | PTE_W);

  // map kernel text executable and read-only.
  kvmmap(kpgtbl, KERNBASE, KERNBASE, (uint64)etext - KERNBASE, PTE_R | PTE_X);

  // map kernel data and the physical RAM we'll make use of.
  kvmmap(kpgtbl, (uint64)etext, (uint64)etext, PHYSTOP - (uint64)etext,
         PTE_R | PTE_W);

  // map the trampoline for trap entry/exit to
  // the highest virtual address in the kernel.
  kvmmap(kpgtbl, TRAMPOLINE, (uint64)trampoline, PGSIZE, PTE_R | PTE_X);

  // allocate and map a kernel stack for each process.
  proc_mapstacks(kpgtbl);

  return kpgtbl;
}

// add a mapping to the kernel page table.
// only used when booting.
// does not flush TLB or enable paging.
void
kvmmap(pagetable_t kpgtbl, uint64 va, uint64 pa, uint64 sz, int perm)
{
  if (mappages(kpgtbl, va, sz, pa, perm) != 0)
    panic("kvmmap");
}

// Initialize the kernel_pagetable, shared by all CPUs.
void
kvminit(void)
{
  kernel_pagetable = kvmmake();
}

// Switch the current CPU's h/w page table register to
// the kernel's page table, and enable paging.
void
kvminithart()
{
  // wait for any previous writes to the page table memory to finish.
  sfence_vma();

  w_satp(MAKE_SATP(kernel_pagetable));

  // flush stale entries from the TLB.
  sfence_vma();
}

// Return the address of the PTE in page table pagetable
// that corresponds to virtual address va.  If alloc!=0,
// create any required page-table pages.
//
// The risc-v Sv39 scheme has three levels of page-table
// pages. A page-table page contains 512 64-bit PTEs.
// A 64-bit virtual address is split into five fields:
//   39..63 -- must be zero.
//   30..38 -- 9 bits of level-2 index.
//   21..29 -- 9 bits of level-1 index.
//   12..20 -- 9 bits of level-0 index.
//    0..11 -- 12 bits of byte offset within the page.
pte_t *
walk(pagetable_t pagetable, uint64 va, int alloc)
{
  if (va >= MAXVA)
    panic("walk");

  for (int level = 2; level > 0; level--) {
    pte_t *pte = &pagetable[PX(level, va)];
    if (*pte & PTE_V) {
      pagetable = (pagetable_t)PTE2PA(*pte);
    } else {
      if (!alloc || (pagetable = (pde_t *)kalloc()) == 0)
        return 0;
      memset(pagetable, 0, PGSIZE);
      *pte = PA2PTE(pagetable) | PTE_V;
    }
  }
  return &pagetable[PX(0, va)];
}

// Look up a virtual address, return the physical address,
// or 0 if not mapped.
// Can only be used to look up user pages.
uint64
walkaddr(pagetable_t pagetable, uint64 va)
{
  pte_t *pte;
  uint64 pa;

  if (va >= MAXVA)
    return 0;

  pte = walk(pagetable, va, 0);
  if (pte == 0)
    return 0;
  if ((*pte & PTE_V) == 0)
    return 0;
  if ((*pte & PTE_U) == 0)
    return 0;
  pa = PTE2PA(*pte);
  return pa;
}

// Create PTEs for virtual addresses starting at va that refer to
// physical addresses starting at pa.
// va and size MUST be page-aligned.
// Returns 0 on success, -1 if walk() couldn't
// allocate a needed page-table page.
int
mappages(pagetable_t pagetable, uint64 va, uint64 size, uint64 pa, int perm)
{
  uint64 a, last;
  pte_t *pte;

  if ((va % PGSIZE) != 0)
    panic("mappages: va not aligned");

  if ((size % PGSIZE) != 0)
    panic("mappages: size not aligned");

  if (size == 0)
    panic("mappages: size");

  a = va;
  last = va + size - PGSIZE;
  for (;;) {
    if ((pte = walk(pagetable, a, 1)) == 0)
      return -1;
    if (*pte & (PTE_V | PTE_SWAP))
      panic("mappages: remap");
    *pte = PA2PTE(pa) | perm | PTE_V;
    if (a == last)
      break;
    a += PGSIZE;
    pa += PGSIZE;
  }
  return 0;
}

// create an empty user page table.
// returns 0 if out of memory.
pagetable_t
uvmcreate()
{
  pagetable_t pagetable;
  pagetable = (pagetable_t)kalloc();
  if (pagetable == 0)
    return 0;
  memset(pagetable, 0, PGSIZE);
  return pagetable;
}

// Find the next allocated leaf page table, skipping sparse ranges.
static pte_t *
walk_leaf_range(pagetable_t pt, uint64 va, uint64 *next)
{
  for (int level = 2; level > 0; level--) {
    pte_t pte = pt[PX(level, va)];
    if ((pte & PTE_V) == 0) {
      uint64 span = 1ULL << PXSHIFT(level);
      *next = (va & ~(span - 1)) + span;
      return 0;
    }
    pt = (pagetable_t)PTE2PA(pte);
  }
  *next = va + PGSIZE;
  return &pt[PX(0, va)];
}

// Remove npages of mappings starting from va. va must be
// page-aligned. It's OK if the mappings don't exist.
// Optionally free the physical memory.
void
uvmunmap(pagetable_t pagetable, uint64 va, uint64 npages, int do_free)
{
  uint64 next;
  uint64 end = va + npages * PGSIZE;

  if ((va % PGSIZE) != 0)
    panic("uvmunmap: not aligned");

  for (uint64 a = va; a < end; a = next) {
    pte_t *pte = walk_leaf_range(pagetable, a, &next);
    if (pte == 0)
      continue;
    if (*pte & PTE_SWAP) {
      if (!do_free)
        panic("uvmunmap: swap");
      swap_slot_free(*pte >> 10);
    } else if (do_free && (*pte & PTE_V)) {
      uint64 pa = PTE2PA(*pte);
      kfree((void *)pa);
    }
    *pte = 0;
  }
}

// The owner is either the current process in the kernel or a parked process
// claimed by reclaim_other(). Its user TLB is flushed by the trampoline.
void *
uvmreclaim(struct proc *p, uint64 end, uint64 keep_lo, uint64 keep_hi)
{
  uint64 start = p->heapbase;
  if (start == 0 || start >= end || swap_free_slots() == 0)
    return 0;

  uint64 va = p->swap_cursor;
  if (va < start || va >= end)
    va = start;
  uint64 first = va;
  for (int pass = 0; pass < 2; pass++) {
    do {
      uint64 candidate = va;
      pte_t *pte = walk_leaf_range(p->pagetable, candidate, &va);
      if (va >= end || (candidate < first && va > first))
        va = candidate < first ? first : start;
      if (!pte || (*pte & (PTE_V | PTE_U | PTE_W)) != (PTE_V | PTE_U | PTE_W) ||
          (candidate >= keep_lo && candidate < keep_hi))
        continue;
      if (*pte & PTE_A) {
        *pte &= ~PTE_A;
        continue;
      }

      int slot = swap_slot_alloc();
      if (slot < 0)
        return 0;
      void *page = (void *)PTE2PA(*pte);
      if (swap_page_write(slot, page, p != myproc()) < 0) {
        swap_slot_free(slot);
        return 0;
      }
      *pte = ((uint64)slot << 10) | (*pte & (PTE_R | PTE_W | PTE_U)) | PTE_SWAP;
      p->swap_cursor = va;
      return page;
    } while (va != first);
  }
  return 0;
}

static void *
userpage(struct proc *p, uint64 end, uint64 keep_lo, uint64 keep_hi)
{
  void *page = kalloc_user();
  if (page || !intr_get())
    return page;
  page = reclaim_other(p);
  if (page)
    return page;
  page = uvmreclaim(p, end, keep_lo, keep_hi);
  if (page)
    return page;
  page = kalloc_user();
  if (page)
    return page;
  page = reclaim_after_tick(p);
  return page ? page : kalloc_user();
}

// Allocate PTEs and physical memory to grow a process from oldsz to
// newsz, which need not be page aligned.  Returns new size or 0 on error.
static uint64
alloc_range(pagetable_t pagetable, uint64 oldsz, uint64 newsz, int xperm,
            struct proc *owner)
{
  char *mem;
  uint64 a;

  if (newsz < oldsz)
    return oldsz;

  oldsz = PGROUNDUP(oldsz);
  for (a = oldsz; a < newsz; a += PGSIZE) {
    mem = owner ? userpage(owner, a, 0, 0) : kalloc();
    if (mem == 0) {
      uvmdealloc(pagetable, a, oldsz);
      return 0;
    }
    memset(mem, 0, PGSIZE);
    if (mappages(pagetable, a, PGSIZE, (uint64)mem, PTE_R | PTE_U | xperm) !=
        0) {
      kfree(mem);
      uvmdealloc(pagetable, a, oldsz);
      return 0;
    }
  }
  return newsz;
}

uint64
uvmalloc(pagetable_t pagetable, uint64 oldsz, uint64 newsz, int xperm)
{
  return alloc_range(pagetable, oldsz, newsz, xperm, 0);
}

uint64
uvmgrow(struct proc *p, uint64 newsz)
{
  uint64 pages = (PGROUNDUP(newsz) - PGROUNDUP(p->sz)) / PGSIZE;
  if (pages > kfreepages() + swap_free_slots())
    return 0;
  return alloc_range(p->pagetable, p->sz, newsz, PTE_W, p);
}

// Free empty page-table pages intersecting an unmapped range. Invalid
// leaves with PTE_SWAP still own a slot and keep their table alive.
static int
prune_tables(pagetable_t pt, int level, uint64 base, uint64 lo, uint64 hi)
{
  uint64 span = 1ULL << PXSHIFT(level);
  int empty = 1;
  for (int i = 0; i < 512; i++) {
    if (pt[i] == 0)
      continue;
    uint64 entry = base + i * span;
    if (level > 0 && (pt[i] & PTE_V) && entry < hi && entry + span > lo) {
      pagetable_t child = (pagetable_t)PTE2PA(pt[i]);
      if (prune_tables(child, level - 1, entry, lo, hi)) {
        pt[i] = 0;
        kfree(child);
        continue;
      }
    }
    if (level == 0)
      return 0;
    empty = 0;
  }
  return empty;
}

// Deallocate user pages to bring the process size from oldsz to
// newsz.  oldsz and newsz need not be page-aligned, nor does newsz
// need to be less than oldsz.  oldsz can be larger than the actual
// process size.  Returns the new process size.
uint64
uvmdealloc(pagetable_t pagetable, uint64 oldsz, uint64 newsz)
{
  if (newsz >= oldsz)
    return oldsz;

  if (PGROUNDUP(newsz) < PGROUNDUP(oldsz)) {
    uint64 lo = PGROUNDUP(newsz);
    uint64 hi = PGROUNDUP(oldsz);
    uvmunmap(pagetable, lo, (hi - lo) / PGSIZE, 1);
    prune_tables(pagetable, 2, 0, lo, hi);
  }

  return newsz;
}

// Recursively free page-table pages.
// All leaf mappings must already have been removed.
void
freewalk(pagetable_t pagetable)
{
  // there are 2^9 = 512 PTEs in a page table.
  for (int i = 0; i < 512; i++) {
    pte_t pte = pagetable[i];
    if ((pte & PTE_V) && (pte & (PTE_R | PTE_W | PTE_X)) == 0) {
      // this PTE points to a lower-level page table.
      uint64 child = PTE2PA(pte);
      freewalk((pagetable_t)child);
      pagetable[i] = 0;
    } else if (pte & (PTE_V | PTE_SWAP)) {
      panic("freewalk: leaf");
    }
  }
  kfree((void *)pagetable);
}

// Free user memory pages,
// then free page-table pages.
void
uvmfree(pagetable_t pagetable, uint64 sz)
{
  if (sz > 0)
    uvmunmap(pagetable, 0, PGROUNDUP(sz) / PGSIZE, 1);
  freewalk(pagetable);
}

// Given a parent process's page table, copy
// its memory into a child's page table.
// Copies both the page table and the
// physical memory.
// returns 0 on success, -1 on failure.
// frees any allocated pages on failure.
int
uvmcopy(pagetable_t old, pagetable_t new, uint64 sz)
{
  uint64 i, next;
  struct proc *p = myproc();

  for (i = 0; i < sz; i = next) {
    pte_t *pte = walk_leaf_range(old, i, &next);
    if (pte == 0 || *pte == 0)
      continue;
    if (*pte & PTE_SWAP) {
      pte_t *child = walk(new, i, 1);
      if (child == 0)
        goto err;
      // The disk snapshot is immutable. Each owner gets its own frame on fault.
      swap_slot_hold(*pte >> 10);
      *child = *pte;
      continue;
    }

    char *mem = userpage(p, sz, i, i + PGSIZE);
    if (mem == 0)
      goto err;
    memmove(mem, (char *)PTE2PA(*pte), PGSIZE);
    if (mappages(new, i, PGSIZE, (uint64)mem, PTE_FLAGS(*pte)) != 0) {
      kfree(mem);
      goto err;
    }
  }
  return 0;

err:
  uvmunmap(new, 0, i / PGSIZE, 1);
  return -1;
}

// mark a PTE invalid for user access.
// used by exec for the user stack guard page.
void
uvmclear(pagetable_t pagetable, uint64 va)
{
  pte_t *pte;

  pte = walk(pagetable, va, 0);
  if (pte == 0)
    panic("uvmclear");
  *pte &= ~PTE_U;
}

// Copy from kernel to user.
// Copy len bytes from src to virtual address dstva in a given page table.
// Return 0 on success, -1 on error.
int
copyout(pagetable_t pagetable, uint64 psz, uint64 dstva, char *src, uint64 len)
{
  uint64 n, va0, pa0;
  pte_t *pte;

  while (len > 0) {
    va0 = PGROUNDDOWN(dstva);
    if (va0 >= MAXVA)
      return -1;

    pa0 = walkaddr(pagetable, va0);
    if (pa0 == 0) {
      if ((pa0 = vmfault(pagetable, psz, va0, 0)) == 0) {
        return -1;
      }
    }

    pte = walk(pagetable, va0, 0);
    // forbid copyout over read-only user text pages.
    if ((*pte & PTE_W) == 0)
      return -1;
    *pte |= PTE_A | PTE_D;

    n = PGSIZE - (dstva - va0);
    if (n > len)
      n = len;
    memmove((void *)(pa0 + (dstva - va0)), src, n);

    len -= n;
    src += n;
    dstva = va0 + PGSIZE;
  }
  return 0;
}

// Copy from user to kernel.
// Copy len bytes to dst from virtual address srcva in a given page table.
// Return 0 on success, -1 on error.
int
copyin(pagetable_t pagetable, uint64 psz, char *dst, uint64 srcva, uint64 len)
{
  uint64 n, va0, pa0;

  while (len > 0) {
    va0 = PGROUNDDOWN(srcva);
    pa0 = walkaddr(pagetable, va0);
    if (pa0 == 0) {
      if ((pa0 = vmfault(pagetable, psz, va0, 1)) == 0) {
        return -1;
      }
    }
    *walk(pagetable, va0, 0) |= PTE_A;
    n = PGSIZE - (srcva - va0);
    if (n > len)
      n = len;
    memmove(dst, (void *)(pa0 + (srcva - va0)), n);

    len -= n;
    dst += n;
    srcva = va0 + PGSIZE;
  }
  return 0;
}

// Copy a null-terminated string from user to kernel.
// Copy bytes to dst from virtual address srcva in a given page table,
// until a '\0', or max.
// Return 0 on success, -1 on error.
int
copyinstr(pagetable_t pagetable, uint64 psz, char *dst, uint64 srcva,
          uint64 max)
{
  uint64 n, va0, pa0;
  int got_null = 0;

  while (got_null == 0 && max > 0) {
    va0 = PGROUNDDOWN(srcva);
    pa0 = walkaddr(pagetable, va0);
    if (pa0 == 0) {
      if ((pa0 = vmfault(pagetable, psz, va0, 1)) == 0) {
        return -1;
      }
    }
    *walk(pagetable, va0, 0) |= PTE_A;
    n = PGSIZE - (srcva - va0);
    if (n > max)
      n = max;

    char *p = (char *)(pa0 + (srcva - va0));
    while (n > 0) {
      if (*p == '\0') {
        *dst = '\0';
        got_null = 1;
        break;
      } else {
        *dst = *p;
      }
      --n;
      --max;
      p++;
      dst++;
    }

    srcva = va0 + PGSIZE;
  }
  if (got_null) {
    return 0;
  } else {
    return -1;
  }
}

// Resolve a missing page while preserving the listed range during reclaim.
static uint64
fault_page(pagetable_t pt, uint64 sz, uint64 va, int read, uint64 keep_lo,
           uint64 keep_hi)
{
  if (va >= sz || va >= MAXVA)
    return 0;
  va = PGROUNDDOWN(va);
  pte_t *pte = walk(pt, va, 0);
  if (pte && (*pte & PTE_V))
    return 0;

  struct proc *p = myproc();
  int own = p && p->pagetable == pt;
  if (pte && (*pte & PTE_SWAP)) {
    if (!own || !intr_get() || (!read && (*pte & PTE_W) == 0))
      return 0;
    int slot = *pte >> 10;
    void *page = userpage(p, sz, keep_lo, keep_hi);
    if (page == 0)
      page =
        kalloc(); // A successful page-in can release a slot on a full disk.
    if (page == 0)
      return 0;
    if (swap_page_read(slot, page) < 0) {
      kfree(page);
      return 0;
    }
    *pte = PA2PTE(page) | (*pte & (PTE_R | PTE_W | PTE_U)) | PTE_V | PTE_A;
    swap_slot_free(slot);
    return (uint64)page;
  }

  void *page = own ? userpage(p, sz, keep_lo, keep_hi) : kalloc();
  if (page == 0)
    return 0;
  memset(page, 0, PGSIZE);
  if (mappages(pt, va, PGSIZE, (uint64)page, PTE_W | PTE_U | PTE_R) < 0) {
    kfree(page);
    return 0;
  }
  return (uint64)page;
}

uint64
vmfault(pagetable_t pt, uint64 sz, uint64 va, int read)
{
  return fault_page(pt, sz, va, read, 0, 0);
}

// Resolve a small buffer before taking a spinlock. The running process
// cannot be reclaimed remotely, and later pages preserve the earlier ones.
int
uvmprepare(struct proc *p, uint64 va, uint64 len, int write)
{
  if (len == 0)
    return 0;
  if (va >= MAXVA || len > MAXVA - va)
    return -1;
  uint64 start = PGROUNDDOWN(va);
  uint64 end = PGROUNDUP(va + len);
  for (uint64 page = start; page < end; page += PGSIZE) {
    if (walkaddr(p->pagetable, page) == 0 &&
        fault_page(p->pagetable, p->sz, page, !write, start, end) == 0)
      return -1;
    if (write && (*walk(p->pagetable, page, 0) & PTE_W) == 0)
      return -1;
  }
  return 0;
}
