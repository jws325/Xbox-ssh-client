#ifndef XSSH_DRUM_PRIORITY_TEST_XBOXKRNL_H
#define XSSH_DRUM_PRIORITY_TEST_XBOXKRNL_H
#include <stddef.h>
#include <stdint.h>
#define PAGE_SIZE 4096u
#define PAGE_READWRITE 0x04u
void *MmAllocateContiguousMemoryEx(size_t,uintptr_t,uintptr_t,size_t,unsigned);
void MmFreeContiguousMemory(void *);
void *KeGetCurrentThread(void);
long KeSetBasePriorityThread(void *,long);
#endif
