#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "fs.h"
#include "param.h"
#include "spinlock.h"
#include "swap.h"

_Static_assert(SWAP_SLOT_SIZE == PGSIZE, "swap slot must hold one page");

static struct {
  struct spinlock lock;
  uint next;
  uint free;
  struct swapstats stats;
  ushort refs[SWAP_SLOTS];
} slots;

void
swapinit(void)
{
  initlock(&slots.lock, "swap");
  slots.free = SWAP_SLOTS;
}

uint
swap_free_slots(void)
{
  acquire(&slots.lock);
  uint free = slots.free;
  release(&slots.lock);
  return free;
}

int
swap_slot_alloc(void)
{
  acquire(&slots.lock);
  if (slots.free == 0) {
    release(&slots.lock);
    return -1;
  }

  uint slot = slots.next;
  while (slots.refs[slot] != 0)
    slot = (slot + 1) % SWAP_SLOTS;
  slots.refs[slot] = 1;
  slots.next = (slot + 1) % SWAP_SLOTS;
  slots.free--;
  release(&slots.lock);
  return slot;
}

void
swap_slot_hold(int slot)
{
  acquire(&slots.lock);
  if (slot < 0 || slot >= SWAP_SLOTS || slots.refs[slot] == 0)
    panic("swap_slot_hold");
  slots.refs[slot]++;
  release(&slots.lock);
}

void
swap_slot_free(int slot)
{
  acquire(&slots.lock);
  if (slot < 0 || slot >= SWAP_SLOTS || slots.refs[slot] == 0)
    panic("swap_slot_free");
  if (--slots.refs[slot] == 0)
    slots.free++;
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
  if (swap_transfer(slot, page, 0) < 0)
    return -1;
  acquire(&slots.lock);
  slots.stats.pageins++;
  release(&slots.lock);
  return 0;
}

int
swap_page_write(int slot, void *page, int remote)
{
  if (swap_transfer(slot, page, 1) < 0)
    return -1;
  acquire(&slots.lock);
  slots.stats.pageouts++;
  slots.stats.remote_pageouts += remote;
  release(&slots.lock);
  return 0;
}

void
swap_getstats(struct swapstats *result)
{
  acquire(&slots.lock);
  *result = slots.stats;
  result->used_slots = SWAP_SLOTS - slots.free;
  result->total_slots = SWAP_SLOTS;
  release(&slots.lock);
}
