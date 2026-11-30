#include "kernel/types.h"
#include "kernel/riscv.h"
#include "kernel/memlayout.h"
#include "kernel/fcntl.h"
#include "kernel/swap.h"
#include "user/user.h"

#define MIB (1024 * 1024)

static void
fail(char *what)
{
  fprintf(2, "swaptest: %s\n", what);
  exit(1);
}

static struct swapstats
stats(void)
{
  struct swapstats s;
  if (swapstat(&s) < 0)
    fail("cannot read swap counters");
  return s;
}

static void
wait_ok(int child)
{
  int status;
  if (wait(&status) != child || status != 0)
    fail("child failed");
}

static void
fill(char *region, int bytes)
{
  for (int offset = 0; offset < bytes; offset += PGSIZE) {
    *(uint *)(region + offset) = offset ^ 0x5a5a5a5a;
    *(uint *)(region + offset + PGSIZE - sizeof(uint)) = offset ^ 0xa5a5a5a5;
  }
}

static void
verify(char *region, int bytes)
{
  for (int offset = bytes - PGSIZE; offset >= 0; offset -= PGSIZE) {
    if (*(uint *)(region + offset) != (offset ^ 0x5a5a5a5a) ||
        *(uint *)(region + offset + PGSIZE - sizeof(uint)) !=
          (offset ^ 0xa5a5a5a5))
      fail("page contents changed");
  }
}

static void
roundtrip(void)
{
  int bytes = (PHYSTOP - KERNBASE) + 8 * MIB;
  struct swapstats before = stats();
  char *region = sbrklazy(bytes);
  if (region == (char *)-1)
    fail("cannot reserve heap larger than RAM");
  fill(region, bytes);
  verify(region, bytes);

  struct swapstats after = stats();
  if (after.pageouts <= before.pageouts || after.pageins <= before.pageins)
    fail("memory pressure did not exercise disk swap");

  if (sbrk(-bytes) == (char *)-1 || stats().used_slots != before.used_slots)
    fail("shrinking heap did not release swap slots");

  printf("roundtrip: %d MiB, page-outs %lu, page-ins %lu\n", bytes / MIB,
         after.pageouts - before.pageouts, after.pageins - before.pageins);
}

static void
send_byte(int fd, char byte)
{
  if (write(fd, &byte, 1) != 1)
    fail("pipe synchronization write");
}

static char
receive_byte(int fd)
{
  char byte;
  if (read(fd, &byte, 1) != 1)
    fail("pipe synchronization read");
  return byte;
}

static void
cross_process(void)
{
  int to_child[2], from_child[2];
  int bytes = 64 * MIB;
  struct swapstats before = stats();
  if (pipe(to_child) < 0 || pipe(from_child) < 0)
    fail("cannot allocate pipes");

  int worker = fork();
  if (worker < 0)
    fail("cannot create worker");
  if (worker == 0) {
    close(to_child[1]);
    close(from_child[0]);
    char *region = sbrk(bytes);
    if (region == (char *)-1)
      fail("cannot allocate worker heap");
    fill(region, bytes);
    char *path = region + 2 * PGSIZE + 32;
    strcpy(path, "swapio.tmp");
    send_byte(from_child[1], 'r');
    if (receive_byte(to_child[0]) != 'g')
      fail("invalid worker command");

    // A pipe's locked copy must restore the buffers before using them.
    uint64 prior = stats().pageins;
    if (write(from_child[1], region, 1) != 1 ||
        read(to_child[0], region + PGSIZE, 1) != 1 ||
        stats().pageins < prior + 2)
      fail("pipe did not restore swapped user buffers");
    if (region[PGSIZE] != 'b')
      fail("pipe read lost its byte");
    *(uint *)(region + PGSIZE) = PGSIZE ^ 0x5a5a5a5a;

    // Exercise copyinstr and the inode read/write paths on other swapped pages.
    prior = stats().pageins;
    int fd = open(path, O_CREATE | O_WRONLY);
    if (fd < 0 || write(fd, region + 3 * PGSIZE, 1) != 1)
      fail("cannot write file from swapped memory");
    close(fd);
    fd = open(path, O_RDONLY);
    char *file_byte = region + 4 * PGSIZE + 32;
    if (fd < 0 || read(fd, file_byte, 1) != 1 || *file_byte != 0x5a ||
        stats().pageins < prior + 3)
      fail("file I/O did not restore swapped user buffers");
    close(fd);
    unlink(path);

    int child = fork();
    if (child < 0)
      fail("cannot fork with swapped pages");
    if (child == 0) {
      if (*(uint *)(region + 6 * PGSIZE) != ((6 * PGSIZE) ^ 0x5a5a5a5a))
        fail("fork lost swapped data");
      *(uint *)(region + 6 * PGSIZE) = 42;
      exit(0);
    }
    int *status = (int *)(region + 5 * PGSIZE + 32);
    if (wait(status) != child || *status != 0)
      fail("cannot wait with a swapped status buffer");
    verify(region, bytes);
    exit(0);
  }

  close(to_child[0]);
  close(from_child[1]);
  if (receive_byte(from_child[0]) != 'r')
    fail("worker did not initialize");
  int pressure_bytes = (PHYSTOP - KERNBASE) - bytes + 16 * MIB;
  char *pressure = sbrklazy(pressure_bytes);
  if (pressure == (char *)-1)
    fail("cannot reserve pressure heap");
  fill(pressure, pressure_bytes);
  struct swapstats after = stats();
  if (after.remote_pageouts <= before.remote_pageouts)
    fail("no pages reclaimed from the parked worker");

  send_byte(to_child[1], 'g');
  if (receive_byte(from_child[0]) != 0x5a)
    fail("pipe write lost its swapped byte");
  send_byte(to_child[1], 'b');
  close(to_child[1]);
  close(from_child[0]);
  wait_ok(worker);
  verify(pressure, pressure_bytes);
  if (sbrk(-pressure_bytes) == (char *)-1 ||
      stats().used_slots != before.used_slots)
    fail("exit did not release swap slots");

  printf(
    "reclaim: %lu pages evicted from another process, fork, pipe and file I/O OK\n",
    after.remote_pageouts - before.remote_pageouts);
}

static void
exec_cleanup(void)
{
  int child = fork();
  if (child < 0)
    fail("cannot create exec worker");
  if (child == 0) {
    int bytes = (PHYSTOP - KERNBASE) + 4 * MIB;
    char *region = sbrklazy(bytes);
    if (region == (char *)-1)
      fail("cannot reserve exec worker memory");
    fill(region, bytes);
    if (stats().used_slots == 0)
      fail("worker has no swapped mappings before exec");
    char *argv[] = {"swaptest", "after-exec", 0};
    exec("swaptest", argv);
    fail("exec under memory pressure");
  }
  wait_ok(child);
  printf("exec: old swap slots released\n");
}

static void
exhaust(void)
{
  int chunk = 8 * MIB;
  struct swapstats before = stats();
  char *base = sbrk(PGSIZE);
  if (base == (char *)-1)
    fail("cannot allocate sentinel page");
  *(volatile uint *)base = 0x12345678;
  int bytes = PGSIZE;
  while (sbrk(chunk) != (char *)-1)
    bytes += chunk;
  while (sbrk(PGSIZE) != (char *)-1)
    bytes += PGSIZE;
  struct swapstats full = stats();
  if (full.used_slots != full.total_slots)
    fail("growth failed before swap filled");
  if (*(volatile uint *)base != 0x12345678)
    fail("sentinel changed with swap full");
  // Clock may keep the recently accessed sentinel resident. Find an actual
  // page-in by checking untouched zero-filled pages until the counter moves.
  uint64 pageins = stats().pageins;
  for (int offset = PGSIZE; offset < bytes && pageins == full.pageins;
       offset += PGSIZE) {
    if (*(volatile uint *)(base + offset) != 0)
      fail("zero-filled page changed with swap full");
    pageins = stats().pageins;
  }
  if (pageins == full.pageins)
    fail("no page-in with swap full");

  if (sbrk(-bytes) == (char *)-1 || stats().used_slots != before.used_slots)
    fail("full swap did not recover after freeing the heap");
  printf("exhaustion: %u slots filled, existing data still readable\n",
         full.total_slots);
}

int
main(int argc, char **argv)
{
  if (argc == 2 && strcmp(argv[1], "after-exec") == 0) {
    if (stats().used_slots != 0)
      fail("old slots survived exec");
    exit(0);
  }

  roundtrip();
  cross_process();
  exec_cleanup();
  exhaust();
  printf("SWAP TESTS PASSED\n");
  exit(0);
}
