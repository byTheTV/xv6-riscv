#include "types.h"
#include "param.h"
#include "riscv.h"
#include "defs.h"
#include "fs.h"

// /rvspace: '0' off, '1' linear ASLR, '2' cyclic placement in a ring window.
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
