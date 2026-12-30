/* Reads and writes of one descriptor from several threads, in an order the test chooses. The guest file layer is compiled
 * here over a pread that moves the host descriptor's position and stops where the test wants, as Windows allows. */
#define _GNU_SOURCE
#include "runtime.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef _WIN32
#define seek_host _lseeki64
#else
#define seek_host lseek
#endif

static ssize_t moving_pread(int fd,void *buffer,size_t size,int64_t offset);
#undef pread
#define pread moving_pread
#include "../src/runtime_file.c"

static int checks,failures;
#define CHECK(condition) do { ++checks; if (!(condition)) { ++failures; printf("FAIL line %d: %s\n",__LINE__,#condition); } } while (0)

uintptr_t runtime_lookup(const RuntimeExport *table,size_t count,const char *name) {
    for (size_t i=0;i<count;++i) if (!strcmp(table[i].name,name)) return (uintptr_t)table[i].function;
    return 0;
}
int32_t runtime_guest_errno(int e) { return e; }
static int32_t guest_errno_value;
int32_t *runtime_errno(void) { return &guest_errno_value; }

enum { LENGTH=60000, PART=500 };
static unsigned char whole[LENGTH], streamed[LENGTH+PART];
static char root[600];

/* One read, chosen by its offset, stops between its bytes and the return of the host's position. */
static pthread_mutex_t gate=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t moved=PTHREAD_COND_INITIALIZER;
static int64_t held_offset=-1;
static int reached,released;

static ssize_t moving_pread(int fd,void *buffer,size_t size,int64_t offset) {
    const int64_t before=seek_host(fd,0,SEEK_CUR);
    if (seek_host(fd,offset,SEEK_SET)<0) return -1;
    const ssize_t n=read(fd,buffer,(unsigned)size);
    pthread_mutex_lock(&gate);
    if (offset==held_offset) {
        held_offset=-1;
        reached=1;
        pthread_cond_broadcast(&moved);
        while (!released) pthread_cond_wait(&moved,&gate);
    }
    pthread_mutex_unlock(&gate);
    seek_host(fd,before,SEEK_SET);
    return n;
}

typedef struct { int fd, sequential; int64_t offset, got; unsigned char bytes[PART]; pthread_t thread; } Reader;
static void *run_reader(void *argument) {
    Reader *r=argument;
    r->got=r->sequential ? runtime_file_read(r->fd,r->bytes,PART) : runtime_file_pread(r->fd,r->bytes,PART,r->offset);
    return NULL;
}
static void start_held(Reader *r) {
    held_offset=r->offset; reached=released=0;
    if (pthread_create(&r->thread,NULL,run_reader,r)) { puts("FAIL: no thread"); exit(1); }
    pthread_mutex_lock(&gate);
    while (!reached) pthread_cond_wait(&moved,&gate);
    pthread_mutex_unlock(&gate);
}
static void let_go(Reader *r) {
    pthread_mutex_lock(&gate);
    released=1;
    pthread_cond_broadcast(&moved);
    pthread_mutex_unlock(&gate);
    pthread_join(r->thread,NULL);
}

/* As the layer read before it kept the position itself. */
static int64_t former_read(int fd,void *buffer,uint64_t size) {
    const int host=files[fd].host;
    const int64_t at=seek_host(host,0,SEEK_CUR), n=moving_pread(host,buffer,size,at);
    return n>0 && seek_host(host,at+n,SEEK_SET)<0 ? -1 : n;
}
typedef int64_t (*Read)(int,void *,uint64_t);

/* A stream of small reads, with a positioned read held open over its third to sixth part and another one done inside it. */
static int64_t stream(const char *path,Read next) {
    const int fd=(int)runtime_file_open(path,0,0);
    Reader distant={.fd=fd,.offset=40000};
    unsigned char other[PART];
    int64_t total=0,n=0;
    for (int part=0;total<LENGTH && (n=next(fd,streamed+total,PART))>0;++part) {
        total+=n;
        if (part==2) start_held(&distant);
        if (part==4) CHECK(runtime_file_pread(fd,other,PART,10007)==PART && !memcmp(other,whole+10007,PART));
        if (part==5) { let_go(&distant); CHECK(distant.got==PART && !memcmp(distant.bytes,whole+40000,PART)); }
    }
    runtime_file_close(fd);
    return total;
}

static void test_streams(const char *path) {
    memset(streamed,0,sizeof(streamed));
    CHECK(stream(path,runtime_file_read)==LENGTH && !memcmp(streamed,whole,LENGTH));
    memset(streamed,0,sizeof(streamed));
    const int64_t total=stream(path,former_read);
    CHECK(total!=LENGTH || memcmp(streamed,whole,LENGTH)); /* the same order of events broke the former layer */
}

/* Two reads in sequence never get the same part, and the position ends after both. */
static void test_sequence(const char *path) {
    const int fd=(int)runtime_file_open(path,0,0);
    Reader first={.fd=fd,.sequential=1,.offset=0},second={.fd=fd,.sequential=1};
    start_held(&first);
    CHECK(!pthread_create(&second.thread,NULL,run_reader,&second));
    let_go(&first);
    pthread_join(second.thread,NULL);
    CHECK(first.got==PART && !memcmp(first.bytes,whole,PART) && second.got==PART && !memcmp(second.bytes,whole+PART,PART));
    CHECK(runtime_file_lseek(fd,0,SEEK_CUR)==2*PART);

    Reader distant={.fd=fd,.offset=30000};
    start_held(&distant);
    CHECK(runtime_file_lseek(fd,0,SEEK_CUR)==2*PART && runtime_file_lseek(fd,-PART,SEEK_CUR)==PART && runtime_file_lseek(fd,-7,SEEK_END)==LENGTH-7);
    let_go(&distant);
    unsigned char end[PART];
    CHECK(runtime_file_read(fd,end,PART)==7 && !memcmp(end,whole+LENGTH-7,7) && runtime_file_read(fd,end,PART)==0);
    CHECK(runtime_file_lseek(fd,-1,SEEK_SET)==-EINVAL && runtime_file_lseek(fd,INT64_MAX,SEEK_CUR)==-EINVAL && runtime_file_lseek(fd,0,SEEK_CUR)==LENGTH);
    CHECK(runtime_file_write(fd,"x",1)==-EBADF || runtime_file_write(fd,"x",1)==-EROFS);
    runtime_file_close(fd);
    const int again=(int)runtime_file_open(path,0,0);
    CHECK(runtime_file_lseek(again,0,SEEK_CUR)==0); /* a descriptor's number is used again, its position is not */
    runtime_file_close(again);
}

static void test_writes(void) {
    const char path[]="/data/written.bin";
    const int fd=(int)runtime_file_open(path,2|0x200|0x400,0644);
    CHECK(fd>=3 && runtime_file_write(fd,whole,2000)==2000 && runtime_file_lseek(fd,1000,SEEK_SET)==1000);
    Reader held={.fd=fd,.offset=1500};
    start_held(&held);
    CHECK(runtime_file_write(fd,"between",7)==7);
    let_go(&held);
    CHECK(runtime_file_write(fd,"!",1)==1 && runtime_file_lseek(fd,0,SEEK_CUR)==1008);
    char back[8];
    CHECK(runtime_file_pread(fd,back,8,1000)==8 && !memcmp(back,"between!",8) && runtime_file_lseek(fd,0,SEEK_END)==2000);
    runtime_file_close(fd);

    const int more=(int)runtime_file_open(path,1|8,0);
    CHECK(runtime_file_write(more,"end",3)==3 && runtime_file_lseek(more,0,SEEK_SET)==0 && runtime_file_write(more,"!",1)==1);
    CHECK(runtime_file_lseek(more,0,SEEK_CUR)==2004 && runtime_file_read(more,back,1)==-EBADF);
    runtime_file_close(more);
    const int whole_file=(int)runtime_file_open(path,0,0);
    CHECK(runtime_file_pread(whole_file,back,8,2000)==4 && !memcmp(back,"end!",4));
    runtime_file_close(whole_file);
}

int main(void) {
    setvbuf(stdout,NULL,_IONBF,0);
    char app0[700],user[700],file[800];
    snprintf(root,sizeof(root),"%s",TSR_DESCRIPTOR_TEST_ROOT);
    snprintf(app0,sizeof(app0),"%s/app0",root);
    snprintf(user,sizeof(user),"%s/user",root);
    mkdir(root,0755);
    mkdir(app0,0755);
    uint32_t seed=11;
    for (size_t i=0;i<LENGTH;++i) { seed=seed*1103515245u+12345u; whole[i]=(unsigned char)(seed>>16); }
    for (int i=0;i<2;++i) {
        snprintf(file,sizeof(file),"%s/%s.CPK",app0,i ? "LAID" : "PLAIN");
        FILE *f=fopen(file,"wb");
        unsigned char on_disk[LENGTH];
        memcpy(on_disk,whole,LENGTH);
        if (i) memset(on_disk+9000,0,3000);
        if (!f || fwrite(on_disk,1,LENGTH,f)!=LENGTH || fclose(f)) { puts("FAIL: the test's own files cannot be written"); return 1; }
    }
    runtime_file_configure(app0,user);
    const RuntimeFilePatch patch={9000,3000,whole+9000,NULL,0,NULL,NULL};
    CHECK(!runtime_file_overlay("/app0/LAID.CPK",LENGTH,&patch,1));
    test_streams("/app0/PLAIN.CPK");
    test_streams("/app0/LAID.CPK");
    test_sequence("/app0/PLAIN.CPK");
    test_sequence("/app0/LAID.CPK");
    test_writes();
    runtime_file_clear_overlays();
    printf("descriptor reads: %d checks, %d failed\n",checks,failures);
    return failures ? 1 : 0;
}
