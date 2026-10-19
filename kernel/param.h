#define NPROC       64                // maximum number of processes
#define NCPU        8                 // maximum number of CPUs
#define NOFILE      16                // open files per process
#define NFILE       100               // open files per system
#define NINODE      50                // maximum number of active i-nodes
#define NDEV        10                // maximum major device number
#define ROOTDEV     1                 // device number of file system root disk
#define MAXARG      32                // max exec arguments
#define MAXOPBLOCKS 10                // max # of blocks any FS op writes
#define LOGBLOCKS   (MAXOPBLOCKS * 3) // max data blocks in on-disk log
#define NBUF        (MAXOPBLOCKS * 3) // size of disk block cache
#define FSSIZE      2000              // size of file system in blocks
#define MAXPATH     128               // maximum file path name
#define USERSTACK   1                 // user stack pages

// Address space layout randomization (see kernel/exec.c).
#define RANDOMIZE_VA_SPACE 1
#if RANDOMIZE_VA_SPACE
#define ASLR_LOAD_BIAS_MAX_PAGES  256 // max shift of ELF mapping
#define ASLR_STACK_GAP_MAX_PAGES  512 // max pages between program and stack
// Set to 1 to printk load_bias / stack_lo on each exec (noisy).
#define ASLR_DEBUG                0
#endif
