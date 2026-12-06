#ifndef XSSH_DRUM_PRIORITY_TEST_WINDOWS_H
#define XSSH_DRUM_PRIORITY_TEST_WINDOWS_H
#define THREAD_PRIORITY_ABOVE_NORMAL 1
void *GetCurrentThread(void);
int SetThreadPriority(void *,int priority);
#endif
