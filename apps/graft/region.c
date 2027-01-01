/* Per-actor memory regions, as a malloc replacement linked into the program, for it and every library that it loads.
 * Every block carries a header; blocks made while a region is entered are chained to it, so
 * region_kill frees whatever a crashed actor left behind. Blood's own free lists would hand one actor's block
 * to another without telling us, so they are turned off here before Blood starts. A program that has threads by
 * then cannot turn them off, and the first pool ends it. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <setjmp.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
extern void *__libc_malloc(size_t); extern void __libc_free(void *);
#define MAGIC 0x52E610B10CULL
#define HDR 64
typedef struct Hdr { void *base; size_t size; struct Region *r; struct Hdr *prev, *next; uint64_t magic; } Hdr;
typedef struct Region { atomic_flag lock; Hdr *head; } Region;
/* Room for REGIONS of them, whose pages come when they are touched. Each pool has a range. */
#define REGIONS (1ull<<26)
#define RANGES 4096
static Region *table; static struct { uint64_t first,n; } ranges[RANGES]; static int n_ranges; static atomic_flag table_lock=ATOMIC_FLAG_INIT;
static __thread Region *cur;
static __thread uint64_t frees;
__attribute__((constructor)) static void no_free_lists(void){ setenv("BLOOD_RT_NOCACHE","1",1); }
uint64_t cells_region_frees(void){ return frees; }
void cells_region_sure(uint64_t n){ if(frees>=n) return;
  fputs("cells: Blood keeps freed memory, so crashes cannot be cleaned up safely. Call it before this program starts threads.\n",stderr); abort(); }
atomic_ulong region_killed_blocks, region_killed_bytes;
static void lock(Region *r){ while(atomic_flag_test_and_set_explicit(&r->lock,memory_order_acquire)) __builtin_ia32_pause(); }
static void unlock(Region *r){ atomic_flag_clear_explicit(&r->lock,memory_order_release); }
static void link_(Hdr *h, Region *r){ lock(r); h->r=r; h->prev=0; h->next=r->head; if(r->head) r->head->prev=h; r->head=h; unlock(r); }
static void unlink_(Hdr *h){ Region *r=h->r; lock(r); if(h->prev) h->prev->next=h->next; else r->head=h->next; if(h->next) h->next->prev=h->prev; h->r=0; unlock(r); }
static void *mk(size_t n, size_t align){
  if(n > (size_t)1<<46){ errno=ENOMEM; return 0; }
  size_t extra = HDR + (align>16?align:0);
  char *b=__libc_malloc(n+extra); if(!b) return 0;
  char *u=b+HDR; if(align>16) u=(char*)(((uintptr_t)u+align-1)&~(uintptr_t)(align-1));
  Hdr *h=(Hdr*)(u-HDR); h->base=b; h->size=n; h->r=0; h->magic=MAGIC;
  if(cur) link_(h,cur); return u; }
void *malloc(size_t n){ return mk(n,16); }
void free(void *p){ if(!p) return; frees++; Hdr *h=(Hdr*)((char*)p-HDR); if(h->magic!=MAGIC)__builtin_trap(); if(h->r) unlink_(h); h->magic=0; __libc_free(h->base); }
void *calloc(size_t a,size_t b){ size_t n; if(__builtin_mul_overflow(a,b,&n)){errno=ENOMEM;return 0;} void *p=mk(n,16); if(p) memset(p,0,n); return p; }
void *realloc(void *p,size_t n){ if(!p) return malloc(n); if(!n){free(p);return 0;} Hdr *h=(Hdr*)((char*)p-HDR);
  Region *save=cur; cur=h->r; void *q=mk(n,16); cur=save; if(!q) return 0; memcpy(q,p,h->size<n?h->size:n); free(p); return q; }
void *memalign(size_t a,size_t n){ return mk(n,a); }
void *aligned_alloc(size_t a,size_t n){ return mk(n,a); }
int posix_memalign(void **o,size_t a,size_t n){ void *p=mk(n,a); if(!p) return ENOMEM; *o=p; return 0; }
size_t malloc_usable_size(void *p){ return p?((Hdr*)((char*)p-HDR))->size:0; }
uint64_t cells_region_table(uint64_t n){ cur=0; while(atomic_flag_test_and_set(&table_lock)) __builtin_ia32_pause();
  if(!table){ table=mmap(0,REGIONS*sizeof(Region),PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_NORESERVE,-1,0); if(table==MAP_FAILED) abort(); }
  uint64_t at=0; int k=0; while(k<n_ranges&&ranges[k].first-at<n){ at=ranges[k].first+ranges[k].n; k++; } /* they are in order */
  if(n_ranges==RANGES||at+n>REGIONS){ fputs("cells: no room for another pool\n",stderr); abort(); }
  memmove(&ranges[k+1],&ranges[k],(n_ranges-k)*sizeof ranges[0]); ranges[k].first=at; ranges[k].n=n; n_ranges++;
  atomic_flag_clear(&table_lock); return at; }
void cells_region_done(uint64_t first,uint64_t n){
  for(uint64_t i=first;i<first+n;i++){ Region *r=&table[i]; while(r->head) unlink_(r->head); } /* what is left belongs to nobody */
  while(atomic_flag_test_and_set(&table_lock)) __builtin_ia32_pause();
  for(int k=0;k<n_ranges;k++) if(ranges[k].first==first&&ranges[k].n==n){ memmove(&ranges[k],&ranges[k+1],(n_ranges-k-1)*sizeof ranges[0]); n_ranges--; break; }
  atomic_flag_clear(&table_lock); }
void cells_region_enter(uint64_t id){ cur=&table[id]; }
void cells_region_leave(void){ cur=0; }
static Hdr *owned(const uint8_t *p,uint64_t n){ if(!n) return 0; Hdr *h=(Hdr*)(p-HDR); return h->magic==MAGIC?h:0; }
void cells_region_detach(const uint8_t *p,uint64_t n){ Hdr *h=owned(p,n); if(h&&h->r) unlink_(h); }
void cells_region_adopt(uint64_t id,const uint8_t *p,uint64_t n){ Hdr *h=owned(p,n); if(h&&!h->r) link_(h,&table[id]); }
void cells_region_kill(uint64_t id){ Region *r=&table[id]; lock(r); Hdr *h=r->head; r->head=0; unlock(r);
  while(h){ Hdr *n=h->next; region_killed_blocks++; region_killed_bytes+=h->size; h->magic=0; __libc_free(h->base); h=n; } }
/* A trap leaves by longjmp: stop charging the dead actor before the runtime cleans up. */
void _longjmp(jmp_buf j,int v){ static void (*real)(jmp_buf,int) __attribute__((noreturn)); if(!real) *(void**)&real=dlsym(RTLD_NEXT,"_longjmp"); cur=0; real(j,v); }
uint64_t cells_now(void){ struct timespec a; clock_gettime(CLOCK_MONOTONIC,&a); return a.tv_sec*1000000000ull+a.tv_nsec; }
uint64_t cells_wall(void){ struct timespec a; clock_gettime(CLOCK_REALTIME,&a); return a.tv_sec*1000000000ull+a.tv_nsec; }
