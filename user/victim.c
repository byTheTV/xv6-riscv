#include "kernel/types.h"
#include "user/user.h"

#define PAYLOAD_MAX 400

void
vuln(char *input, int n)
{
  char buf[48];
  // memmove, not strcpy: payload is binary and contains NULs (the VA).
  memmove(buf, input, n);
}

void
win(void)
{
  printf("EXPLOIT OK: reached win()\n");
  exit(0);
}

int
main(int argc, char *argv[])
{
  char payload[PAYLOAD_MAX + 1];
  int fd, n;

  if (argc != 2) {
    printf("usage: victim payload\n");
    exit(1);
  }

  fd = open(argv[1], 0);
  if (fd < 0) {
    printf("victim: cannot open %s\n", argv[1]);
    exit(1);
  }
  n = read(fd, payload, PAYLOAD_MAX);
  close(fd);
  if (n < 0) {
    printf("victim: read failed\n");
    exit(1);
  }
  printf("victim: main=%p win=%p\n", main, win);
  vuln(payload, n);
  printf("victim: returned normally (overflow failed)\n");
  exit(0);
}
