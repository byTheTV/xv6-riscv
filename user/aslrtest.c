// Print code and stack addresses to verify ASLR across exec.
#include "kernel/types.h"
#include "user/user.h"

int
main(int argc, char *argv[])
{
  volatile int on_stack = 0;
  printf("aslrtest: main=%p stack=%p\n", main, &on_stack);
  exit(0);
}
