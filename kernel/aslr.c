#include "types.h"
#include "param.h"
#include "riscv.h"
#include "spinlock.h"
#include "defs.h"
#include "fs.h"
#include "proc.h"

// /rvspace: '0' off, '1' linear ASLR, '2' cyclic heap in a ring window.
static int runtime_mode = 1;

void
aslr_refresh(void)
{
#if !RANDOMIZE_VA_SPACE
  return;
#else
  struct inode *ip;
  char buf[4];
  int n;

  runtime_mode = 1;
  // already inside kexec's begin_op
  ip = namei("/rvspace");
  if (ip == 0)
    return;
  ilock(ip);
  n = readi(ip, 0, (uint64)buf, 0, sizeof(buf) - 1);
  iunlockput(ip);
  if (n <= 0)
    return;
  if (buf[0] == '0')
    runtime_mode = 0;
  else if (buf[0] == '2')
    runtime_mode = 2;
  else
    runtime_mode = 1;
#endif
}

int
aslr_mode(void)
{
#if !RANDOMIZE_VA_SPACE
  return 0;
#else
  return runtime_mode;
#endif
}

int
aslr_active(void)
{
  return aslr_mode() != 0;
}

int
aslr_cyclic(void)
{
  return aslr_mode() == 2;
}

uint64
aslr_ring_lo(void)
{
  return PGSIZE;
}

uint64
aslr_ring_len(void)
{
  return (uint64)ASLR_RING_PAGES * PGSIZE;
}

uint64
aslr_ring_hi(void)
{
  return aslr_ring_lo() + aslr_ring_len();
}

// Next page on the ring: (va + PGSIZE) wrapped with %.
uint64
aslr_ring_next_page(uint64 va)
{
  uint64 lo = aslr_ring_lo();
  uint64 len = aslr_ring_len();
  return lo + ((va + PGSIZE - lo) % len);
}

int
aslr_in_heap(struct proc *p, uint64 va)
{
  uint64 hb, ht;

  if (p == 0 || p->ringlo == 0 || p->heapbytes == 0)
    return 0;
  va = PGROUNDDOWN(va);
  if (va < p->ringlo || va >= p->ringhi)
    return 0;
  hb = p->heapbase;
  ht = p->heaptop;
  if (hb < ht)
    return va >= hb && va < ht;
  if (hb > ht)
    return va >= hb || va < ht;
  return 1;
}
