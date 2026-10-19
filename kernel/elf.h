// Format of an ELF executable file

#define ELF_MAGIC 0x464C457FU // "\x7FELF" in little endian

// File header
struct elfhdr {
  uint magic; // must equal ELF_MAGIC
  uchar elf[12];
  ushort type;
  ushort machine;
  uint version;
  uint64 entry;
  uint64 phoff;
  uint64 shoff;
  uint flags;
  ushort ehsize;
  ushort phentsize;
  ushort phnum;
  ushort shentsize;
  ushort shnum;
  ushort shstrndx;
};

// Program section header
struct proghdr {
  uint32 type;
  uint32 flags;
  uint64 off;
  uint64 vaddr;
  uint64 paddr;
  uint64 filesz;
  uint64 memsz;
  uint64 align;
};

// Values for Proghdr type
#define ELF_PROG_LOAD 1

// Flag bits for Proghdr flags
#define ELF_PROG_FLAG_EXEC  1
#define ELF_PROG_FLAG_WRITE 2
#define ELF_PROG_FLAG_READ  4

// Section header (64-bit ELF).
struct elfshdr {
  uint32 name;
  uint32 type;
  uint64 flags;
  uint64 addr;
  uint64 offset;
  uint64 size;
  uint32 link;
  uint32 info;
  uint64 addralign;
  uint64 entsize;
};

struct elfsym {
  uint32 st_name;
  uchar st_info;
  uchar st_other;
  ushort st_shndx;
  uint64 st_value;
  uint64 st_size;
};

#define ELF_SHT_PROGBITS     1
#define ELF_SHT_SYMTAB       2
#define ELF_SHF_WRITE        0x1
#define ELF_SHF_ALLOC        0x2
#define ELF_SHF_EXECINSTR    0x4
#define ELF_STT_FUNC         2
#define ELF_STT_FUNC_MASK(x) ((x) & 0xf)
