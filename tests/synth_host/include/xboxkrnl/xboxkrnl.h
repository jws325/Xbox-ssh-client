#ifndef STUB_XBOXKRNL_H
#define STUB_XBOXKRNL_H
#include <stddef.h>
#include <stdint.h>
#define PAGE_SIZE 4096
#define PAGE_READWRITE 1
void *MmAllocateContiguousMemoryEx(size_t size, uintptr_t low, uintptr_t high, size_t alignment, unsigned protection);
void MmFreeContiguousMemory(void *memory);
#endif
