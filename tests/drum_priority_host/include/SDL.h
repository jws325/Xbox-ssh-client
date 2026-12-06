#ifndef XSSH_DRUM_PRIORITY_TEST_SDL_H
#define XSSH_DRUM_PRIORITY_TEST_SDL_H
#include <stdint.h>
#include <stdlib.h>
#include <pthread.h>
#include <time.h>
#include <semaphore.h>
#include <errno.h>
#include <string.h>
typedef uint8_t Uint8;
typedef uint32_t Uint32;
typedef uint16_t Uint16;
#define AUDIO_S16SYS 0x8010

typedef struct SDL_AudioSpec{int freq;Uint16 format;Uint8 channels;} SDL_AudioSpec;
typedef struct SDL_AudioCVT{
    Uint8 *buf;
    int len,len_cvt,len_mult;
} SDL_AudioCVT;
static inline Uint8 *SDL_LoadWAV(const char *file,SDL_AudioSpec *spec,Uint8 **audio,Uint32 *len){
    (void)file;spec->freq=48000;spec->channels=2;spec->format=AUDIO_S16SYS;
    *len=960u*4u;*audio=malloc(*len);if(*audio)memset(*audio,0,*len);
    return *audio;
}
static inline void SDL_FreeWAV(Uint8 *p){free(p);}
static inline int SDL_BuildAudioCVT(SDL_AudioCVT *c,Uint16 f1,Uint8 c1,int r1,
                                  Uint16 f2,Uint8 c2,int r2){
    (void)f1;(void)c1;(void)r1;(void)f2;(void)c2;(void)r2;
    c->len_mult=1;return 0;
}
static inline int SDL_ConvertAudio(SDL_AudioCVT *c){c->len_cvt=c->len;return 0;}
static inline void *SDL_malloc(size_t n){return malloc(n);}
static inline void SDL_free(void *p){free(p);}
static inline Uint32 SDL_GetTicks(void){
    static struct timespec base={0};struct timespec now;
    clock_gettime(CLOCK_MONOTONIC,&now);
    if(base.tv_sec==0)base=now;
    return (Uint32)((now.tv_sec-base.tv_sec)*1000u+(now.tv_nsec-base.tv_nsec)/1000000L);
}
static inline void SDL_Delay(unsigned ms){
    struct timespec sl={ms/1000u,(long)(ms%1000u)*1000000L};nanosleep(&sl,NULL);
}
typedef struct SDL_sem {sem_t sem;} SDL_sem;
static inline SDL_sem *SDL_CreateSemaphore(unsigned initial){
    SDL_sem *s=calloc(1,sizeof(*s));if(!s)return NULL;
    if(sem_init(&s->sem,0,initial)){free(s);return NULL;}return s;
}
static inline void SDL_DestroySemaphore(SDL_sem *s){if(s){sem_destroy(&s->sem);free(s);}}
static inline int SDL_SemPost(SDL_sem *s){return sem_post(&s->sem);}
static inline int SDL_SemWait(SDL_sem *s){
    while(sem_wait(&s->sem)<0){if(errno!=EINTR)return -1;}return 0;
}
static inline int SDL_SemWaitTimeout(SDL_sem *s,unsigned ms){
    struct timespec deadline;clock_gettime(CLOCK_REALTIME,&deadline);
    deadline.tv_sec+=ms/1000u;
    deadline.tv_nsec+=(long)(ms%1000u)*1000000L;
    if(deadline.tv_nsec>=1000000000L){deadline.tv_sec++;deadline.tv_nsec-=1000000000L;}
    for(;;){int rc=sem_timedwait(&s->sem,&deadline);
        if(rc==0)return 0;
        if(errno!=EINTR)return -1;
    }
}
typedef struct SDL_Thread {pthread_t thread;int (*fn)(void*);void *context;} SDL_Thread;
static void *drum_test_entry(void *ctx){SDL_Thread *s=(SDL_Thread*)ctx;(void)s->fn(s->context);return NULL;}
static inline SDL_Thread *SDL_CreateThread(int (*fn)(void*),const char *name,void *ctx){
    (void)name;SDL_Thread *s=calloc(1,sizeof(*s));if(!s)return NULL;
    s->fn=fn;s->context=ctx;
    if(pthread_create(&s->thread,NULL,drum_test_entry,s)){free(s);return NULL;}
    return s;
}
static inline void SDL_WaitThread(SDL_Thread *s,int *exit_status){
    pthread_join(s->thread,NULL);free(s);if(exit_status)*exit_status=0;
}
#endif
