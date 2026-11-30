#ifndef XV6_SWAP_H
#define XV6_SWAP_H

// The swap area follows the last filesystem block in the disk image.
#define SWAP_SLOT_SIZE 4096
#define SWAP_SLOTS     32768

struct swapstats {
  uint64 pageins;
  uint64 pageouts;
  uint64 remote_pageouts;
  uint used_slots;
  uint total_slots;
};

#endif
