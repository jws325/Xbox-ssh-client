#ifndef XSSH_SYNTH_HOST_SDL_H
#define XSSH_SYNTH_HOST_SDL_H
/* Single-threaded host mock; tests drive synth_pump manually and verify DMA.
   Production uses the real SDL thread for uninterrupted audio generation. */
typedef struct SDL_Thread SDL_Thread;
#define SDL_THREAD_PRIORITY_HIGH 2
#ifdef XSSH_SYNTH_HOST_THREADED
#include <pthread.h>
#include <stdlib.h>
#include <time.h>
struct SDL_Thread {pthread_t tid;int (*fn)(void*);void *ctx;};
static void *synth_host_thread_run(void *arg){
    SDL_Thread *thread=(SDL_Thread*)arg;
    (void)thread->fn(thread->ctx);
    return NULL;
}
static inline int SDL_SetThreadPriority(int priority){(void)priority;return 0;}
static inline SDL_Thread *SDL_CreateThread(int (*fn)(void*), const char *name, void *ctx){
    SDL_Thread *thread=(SDL_Thread*)calloc(1,sizeof(*thread));
    (void)name;
    if(!thread)return NULL;
    thread->fn=fn;thread->ctx=ctx;
    if(pthread_create(&thread->tid,NULL,synth_host_thread_run,thread)!=0){free(thread);return NULL;}
    return thread;
}
static inline void SDL_WaitThread(SDL_Thread *t,int *status){
    if(t){pthread_join(t->tid,NULL);free(t);}if(status)*status=0;
}
static inline void SDL_Delay(unsigned ms){
    struct timespec delay={ms/1000u,(long)(ms%1000u)*1000000L};
    nanosleep(&delay,NULL);
}
#else
struct SDL_Thread {int unused;};
static inline int SDL_SetThreadPriority(int priority){(void)priority;return 0;}
static inline SDL_Thread *SDL_CreateThread(int (*fn)(void*), const char *name, void *ctx){
    static SDL_Thread dummy;
    (void)fn;(void)name;(void)ctx;return &dummy;
}
static inline void SDL_WaitThread(SDL_Thread *t,int *status){(void)t;if(status)*status=0;}
static inline void SDL_Delay(unsigned ms){(void)ms;}
#endif
#endif
