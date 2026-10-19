#include "types.h"
#include "param.h"
#include "riscv.h"
#include "defs.h"
#include "fs.h"
#include "spinlock.h"
#include "proc.h"

// Runtime toggle: file /rvspace on the xv6 disk (first byte '0' = off).
// Short name: xv6 DIRSIZ limits directory entry length (see kernel/fs.h).
static int runtime_aslr = 1;

void
aslr_refresh(void)
{
#if !RANDOMIZE_VA_SPACE
  return;
#else
  struct inode *ip;
  char buf[4];
  int n;

  runtime_aslr = 1;
  begin_op();
  ip = namei("/rvspace");
  if (ip == 0) {
    end_op();
    return;
  }
  ilock(ip);
  n = readi(ip, 0, (uint64)buf, 0, sizeof(buf) - 1);
  iunlockput(ip);
  end_op();
  if (n > 0 && buf[0] == '0')
    runtime_aslr = 0;
#endif
}

int
aslr_active(void)
{
#if !RANDOMIZE_VA_SPACE
  return 0;
#else
  return runtime_aslr;
#endif
}
