#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "fs.h"
#include "param.h"
#include "spinlock.h"
#include "swap.h"

_Static_assert(SWAP_SLOT_SIZE == PGSIZE, "swap slot must hold one page");
_Static_assert(SWAP_SLOTS % 64 == 0, "swap bitmap must contain whole words");

static struct {
  struct spinlock lock;
  uint next;
  uint64 used[SWAP_SLOTS / 64];
} slots;

void
swapinit(void)
{
  initlock(&slots.lock, "swap");
}

int
swap_slot_alloc(void)
{
  acquire(&slots.lock);
  for (uint i = 0; i < SWAP_SLOTS / 64; i++) {
    uint word = (slots.next + i) % (SWAP_SLOTS / 64);
    uint64 available = ~slots.used[word];
    if (available != 0) {
      uint bit = 0;
      while ((available & (1ULL << bit)) == 0)
        bit++;
      slots.used[word] |= 1ULL << bit;
      slots.next = word;
      release(&slots.lock);
      return word * 64 + bit;
    }
  }
  release(&slots.lock);
  return -1;
}

void
swap_slot_free(int slot)
{
  if (slot < 0 || slot >= SWAP_SLOTS)
    panic("swap_slot_free: invalid slot");

  uint word = slot / 64;
  uint64 mask = 1ULL << (slot % 64);
  acquire(&slots.lock);
  if ((slots.used[word] & mask) == 0)
    panic("swap_slot_free: unused slot");
  slots.used[word] &= ~mask;
  release(&slots.lock);
}

// The caller owns the slot and keeps it reserved until the transfer completes.
static int
swap_transfer(int slot, void *page, int write)
{
  if (slot < 0 || slot >= SWAP_SLOTS)
    return -1;

  uint64 sector =
    (uint64)FSSIZE * (BSIZE / 512) + (uint64)slot * (SWAP_SLOT_SIZE / 512);
  return virtio_disk_transfer(sector, page, SWAP_SLOT_SIZE, write);
}

int
swap_page_read(int slot, void *page)
{
  return swap_transfer(slot, page, 0);
}

int
swap_page_write(int slot, void *page)
{
  return swap_transfer(slot, page, 1);
}
