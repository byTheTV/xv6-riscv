#include "types.h"
#include "param.h"

// Simple LCG (glibc-style constants). Good enough for teaching ASLR.
static unsigned long rand_state = 1;

void
rand_init(unsigned long seed)
{
  rand_state = seed ? seed : 1;
}

unsigned long
rand_next(void)
{
  rand_state = rand_state * 1103515245UL + 12345UL;
  return (rand_state / 65536UL) % 32768UL;
}

// Uniform value in [0, max). If max == 0, returns 0.
unsigned long
rand_below(unsigned long max)
{
  if (max == 0)
    return 0;
  return rand_next() % max;
}
