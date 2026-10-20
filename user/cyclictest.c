#include "kernel/types.h"
#include "user/user.h"

int
main(int argc, char *argv[])
{
  volatile int on_stack = 0;
  char *p, *q;
  int i;

  printf("cyclictest: main=%p stack=%p\n", main, &on_stack);
  if ((uint64)&on_stack < (uint64)main)
    printf("cyclictest: WRAP stack < main\n");

  p = sbrk(4096);
  if (p == (char *)-1) {
    printf("cyclictest: sbrk failed\n");
    exit(1);
  }
  p[0] = 42;
  printf("cyclictest: sbrk=%p val=%d\n", p, p[0]);
  if ((uint64)p < (uint64)main)
    printf("cyclictest: WRAP heap < main\n");

  for (i = 0; i < 2048; i++) {
    q = sbrk(4096);
    if (q == (char *)-1)
      break;
    q[0] = 1;
    if ((uint64)q < (uint64)main) {
      printf("cyclictest: WRAP heap < main\n");
      break;
    }
  }
  exit(0);
}
