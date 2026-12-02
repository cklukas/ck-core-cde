/* SPDX-License-Identifier: LGPL-2.0-or-later */
/* Installed C ABI consumer only: no private headers, fake provider or C++.
 * Every case owns a private real filesystem fixture supplied by the driver.
 * Copy is used for acquisition/lifetime, never positive publication on macOS. */
#define _POSIX_C_SOURCE 200809L
#ifdef __APPLE__
#define _DARWIN_C_SOURCE 1
#endif
#include <ck_fs_journal_root.h>
#include <ck_fs_tree.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

#define FIXTURE_PATH_MAX 8192
#define REQUIRE(condition) do { if (!(condition)) { \
    fprintf(stderr,"FAIL %s:%d: %s (errno=%d)\n",__FILE__,__LINE__,#condition,errno); exit(1); } } while (0)
static const char *fixture;
static double now(void) {
    struct timespec t; REQUIRE(clock_gettime(CLOCK_MONOTONIC,&t)==0);
    return (double)t.tv_sec+(double)t.tv_nsec/1000000000.0;
}
static void pause_tick(void) { struct timespec t={0,1000000}; nanosleep(&t,NULL); }
static void path(char out[FIXTURE_PATH_MAX],const char *name) {
    int n=snprintf(out,FIXTURE_PATH_MAX,"%s/%s",fixture,name);
    REQUIRE(n>0 && n<FIXTURE_PATH_MAX);
}
static void directory(const char *name) {
    char p[FIXTURE_PATH_MAX];path(p,name);REQUIRE(mkdir(p,0700)==0);REQUIRE(chmod(p,0700)==0);
}
static void put_file(const char *name,const char *text) {
    char p[FIXTURE_PATH_MAX];path(p,name);
    int fd=open(p,O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC,0600);REQUIRE(fd>=0);
    size_t total=strlen(text),done=0;
    while(done<total) {ssize_t n=write(fd,text+done,total-done);REQUIRE(n>0);done+=(size_t)n;}
    REQUIRE(fsync(fd)==0);REQUIRE(close(fd)==0);
}
static void expect_file(const char *name,const char *text) {
    char p[FIXTURE_PATH_MAX],bytes[256];path(p,name);
    int fd=open(p,O_RDONLY|O_NOFOLLOW|O_CLOEXEC);REQUIRE(fd>=0);
    ssize_t n=read(fd,bytes,sizeof(bytes));REQUIRE(n==(ssize_t)strlen(text));
    REQUIRE(!memcmp(bytes,text,(size_t)n));REQUIRE(close(fd)==0);
}
static unsigned entries(const char *name) {
    char p[FIXTURE_PATH_MAX];path(p,name);DIR *d=opendir(p);REQUIRE(d);
    unsigned count=0;struct dirent *e;
    errno=0;
    while((e=readdir(d))) if(strcmp(e->d_name,".") && strcmp(e->d_name,"..")) ++count;
    REQUIRE(errno==0);REQUIRE(closedir(d)==0);return count;
}
typedef struct {
    ckfe_engine *engine;
    ckfe_directory *parent;
    ckfe_entry *source,*target;
    ckfe_error error;
} Context;
static void context_open(Context *c,int trees) {
    memset(c,0,sizeof(*c));ckfe_error_init(&c->error);
    REQUIRE(ckfe_engine_create(&c->engine)==CKFE_API_OK && c->engine);
    REQUIRE(ckfe_directory_open_utf8(c->engine,fixture,0,&c->parent,&c->error)==CKFE_API_OK && c->parent);
    if(trees) {
        directory("source");directory("target");put_file("source/item","source is unchanged\n");
        REQUIRE(ckfe_entry_open_utf8(c->parent,"source",&c->source,&c->error)==CKFE_API_OK && c->source);
        REQUIRE(ckfe_entry_open_utf8(c->parent,"target",&c->target,&c->error)==CKFE_API_OK && c->target);
    }
}
static void context_close(Context *c) {
    ckfe_entry_destroy(c->source);c->source=NULL;ckfe_entry_destroy(c->target);c->target=NULL;
    ckfe_directory_destroy(c->parent);c->parent=NULL;ckfe_engine_destroy(c->engine);c->engine=NULL;
    ckfe_error_free(&c->error);
}
static ckfjr_root *root_start(ckfe_directory *parent,const char *child,uint32_t disposition) {
    ckfjr_options_v1 o;ckfjr_options_init_v1(&o);o.parent=parent;o.disposition=disposition;
    if(child) {o.child.data=child;o.child.byte_count=strlen(child);}
    ckfjr_root *root=NULL;ckfe_api_status api=ckfjr_start_v1(&o,&root);
    if(api!=CKFE_API_OK) fprintf(stderr,"Root admission rejected: api=%u\n",api);
    REQUIRE(api==CKFE_API_OK && root);return root;
}
static ckfjr_snapshot_v1 root_wait(ckfjr_root *root,int drained) {
    ckfjr_snapshot_v1 s;double until=now()+10;
    do {
        ckfjr_snapshot_init_v1(&s);REQUIRE(ckfjr_poll_v1(root,&s)==CKFE_API_OK);
        if(drained?s.worker_drained:(s.state==CKFJR_READY || s.worker_drained)) return s;
        REQUIRE(ckfjr_wait_v1(root,10)==CKFE_API_OK);
    } while(now()<until);
    fprintf(stderr,"Root timeout: state=%u drained=%u %u/%u/%lld %.96s\n",s.state,s.worker_drained,s.failure_state,s.failure_domain,(long long)s.failure_code,s.failure_operation);
    exit(1);
}
static ckfjr_snapshot_v1 root_ready(ckfjr_root *root) {
    ckfjr_snapshot_v1 s=root_wait(root,0);
    if(s.state!=CKFJR_READY) fprintf(stderr,"Root preparation rejected: state=%u drained=%u %u/%u/%lld %.96s\n",s.state,s.worker_drained,s.failure_state,s.failure_domain,(long long)s.failure_code,s.failure_operation);
    REQUIRE(s.state==CKFJR_READY && !s.worker_drained);
    REQUIRE(s.acquired_directories && s.flushed_directories && s.flushed_directories<=s.acquired_directories);
    REQUIRE(s.identity_scheme!=CKFSP_ID_UNKNOWN);
    printf("OBSERVE root_ready acquired=%u flushed=%u creates=%u identity=%u object=",s.acquired_directories,s.flushed_directories,s.directory_creates,s.identity_scheme);
    for(unsigned i=0;i<16;++i)printf("%02x",s.object[i]);
    putchar('\n');return s;
}
static ckfjr_snapshot_v1 root_finish(ckfjr_root *root,uint32_t expected) {
    double start=now();REQUIRE(ckfjr_finish_v1(root)==CKFE_API_OK);
    REQUIRE(now()-start<.5);ckfjr_snapshot_v1 s=root_wait(root,1);
    if(s.state!=expected) fprintf(stderr,"Root final outcome: state=%u expected=%u drained=%u %u/%u/%lld %.96s\n",s.state,expected,s.worker_drained,s.failure_state,s.failure_domain,(long long)s.failure_code,s.failure_operation);
    REQUIRE(s.state==expected && s.worker_drained);
    printf("OBSERVE root_final state=%u drained=%u failure=%u/%u/%lld operation=%.96s\n",s.state,s.worker_drained,s.failure_state,s.failure_domain,(long long)s.failure_code,s.failure_operation);
    uint32_t done=0;REQUIRE(ckfjr_worker_drained_v1(root,&done)==CKFE_API_OK && done);
    return s;
}
static ckfet_snapshot_v1 tree_wait(ckfet_job *job,int drained) {
    ckfet_snapshot_v1 s;memset(&s,0,sizeof(s));double until=now()+10;
    do {
        REQUIRE(ckfet_poll_v1(job,&s)==CKFE_API_OK);
        uint32_t done=0;REQUIRE(ckfet_worker_drained_v1(job,&done)==CKFE_API_OK);
        if(drained?done:(s.state==CKFET_AWAITING_REVIEW || s.state>=CKFET_COMPLETE)) return s;
        pause_tick();
    } while(now()<until);
    fprintf(stderr,"Tree timeout: state=%u %u/%u/%lld\n",s.state,s.failure_state,s.failure_domain,(long long)s.failure_code);exit(1);
}
static void tree_cancel(ckfet_job *job) {
    ckfet_request_cancel(job);ckfet_snapshot_v1 s=tree_wait(job,1);
    REQUIRE(s.state==CKFET_CANCELLED);uint32_t done=0;
    REQUIRE(ckfet_worker_drained_v1(job,&done)==CKFE_API_OK && done);
}
static void options(ckfet_options_v1 *o,uint32_t profile,const char *hint) {
    ckfet_options_init_v1(o);o->profile=profile;
    o->metadata_scope=profile==CKFSP_COMPARE ? CKFE_METADATA_COMPLETE_V1 : CKFE_METADATA_ORDINARY_CALLER_VISIBLE_V1;
    o->metadata_ownership=profile==CKFSP_COMPARE ? CKFE_OWNERSHIP_ORIGINAL : CKFE_OWNERSHIP_CURRENT_CALLER;
    o->allow_metadata_loss=0;o->filters.allowed_kind_mask=CKFSP_ALL_KINDS;o->filters.maximum_depth=32;
    if(profile!=CKFSP_COMPARE)o->operation_id[0]=73;
    o->journal_root=(ckfet_native){hint,strlen(hint),CKFET_POSIX_BYTES,0};
}
static void expect_no_hint(void) {
    char p[FIXTURE_PATH_MAX];struct stat st;path(p,"must-not-resolve");
    REQUIRE(lstat(p,&st)<0 && errno==ENOENT);
}
static void result(const char *name,const char *detail) {
    printf("RESULT {\"case\":\"%s\",\"status\":\"PASS\",\"detail\":\"%s\"}\n",name,detail);
}
static void invalid_start(const ckfjr_options_v1 *o) {
    ckfjr_root *out=(ckfjr_root *)(uintptr_t)1;
    REQUIRE(ckfjr_start_v1(o,&out)==CKFE_API_INVALID_ARGUMENT && !out);
}
static void initializers(void) {
    ckfjr_native_v1 n;ckfjr_options_v1 o;ckfjr_snapshot_v1 s;
    memset(&n,0xa5,sizeof(n));memset(&o,0xa5,sizeof(o));memset(&s,0xa5,sizeof(s));
    ckfjr_native_init_v1(&n);ckfjr_options_init_v1(&o);ckfjr_snapshot_init_v1(&s);
    REQUIRE(n.version==CKFJR_VERSION && n.struct_size==sizeof(n) && !n.encoding && !n.reserved && !n.data && !n.byte_count);
    REQUIRE(o.version==CKFJR_VERSION && o.struct_size==sizeof(o) && !o.parent && !o.disposition && o.max_ancestors==256);
    REQUIRE(o.child.version==CKFJR_VERSION && o.child.struct_size==sizeof(o.child) && !o.child.data && !o.child.byte_count);
    REQUIRE(s.version==CKFJR_VERSION && s.struct_size==sizeof(s) && !s.sequence && !s.worker_drained && !s.failure_domain);
    for(unsigned i=0;i<4;++i)REQUIRE(!o.reserved_words[i] && !s.reserved_words[i]);
    for(unsigned i=0;i<16;++i)REQUIRE(!s.volume[i] && !s.object[i]);
    ckfjr_native_init_v1(NULL);ckfjr_options_init_v1(NULL);ckfjr_snapshot_init_v1(NULL);
    invalid_start(NULL);invalid_start(&o);REQUIRE(ckfjr_start_v1(&o,NULL)==CKFE_API_INVALID_ARGUMENT);
    ckfjr_root *alias=(ckfjr_root *)(uintptr_t)1;
    REQUIRE(ckfjr_retain_v1(NULL,&alias)==CKFE_API_INVALID_ARGUMENT && !alias);
    uint32_t drained=99;REQUIRE(ckfjr_worker_drained_v1(NULL,&drained)==CKFE_API_INVALID_ARGUMENT && !drained);
    REQUIRE(ckfjr_worker_drained_v1(NULL,NULL)==CKFE_API_INVALID_ARGUMENT);
    REQUIRE(ckfjr_poll_v1(NULL,&s)==CKFE_API_INVALID_ARGUMENT);
    REQUIRE(ckfjr_finish_v1(NULL)==CKFE_API_INVALID_ARGUMENT && ckfjr_cancel_v1(NULL)==CKFE_API_INVALID_ARGUMENT);
    REQUIRE(ckfjr_wait_v1(NULL,0)==CKFE_API_INVALID_ARGUMENT);ckfjr_release(NULL);
    result("initializers-invalid-outputs","versioned initialized fields and cleared failure outputs; NULL release is safe");
}
static void malformed_options(void) {
    Context c;context_open(&c,0);ckfjr_options_v1 base,o;ckfjr_options_init_v1(&base);
    base.parent=c.parent;base.disposition=CKFJR_PROVISION_CHILD;base.child.data="child";base.child.byte_count=5;
    o=base;o.version=2;invalid_start(&o);o=base;--o.struct_size;invalid_start(&o);
    o=base;o.reserved_words[3]=1;invalid_start(&o);o=base;o.max_ancestors=0;invalid_start(&o);
    o=base;o.max_ancestors=4097;invalid_start(&o);o=base;o.disposition=3;invalid_start(&o);
    o=base;o.child.version=2;invalid_start(&o);o=base;--o.child.struct_size;invalid_start(&o);
    o=base;o.child.reserved=1;invalid_start(&o);o=base;o.child.encoding=2;invalid_start(&o);
    o=base;o.child.byte_count=65537;invalid_start(&o);o=base;o.child.byte_count=0;invalid_start(&o);
    o=base;o.child.data=NULL;invalid_start(&o);o=base;o.child.encoding=CKFJR_UTF16;o.child.byte_count=1;invalid_start(&o);
    o=base;o.child.data="a/b";o.child.byte_count=3;invalid_start(&o);
    o=base;o.child.data="..";o.child.byte_count=2;invalid_start(&o);
    const char zero[3]={'a',0,'b'};o=base;o.child.data=zero;o.child.byte_count=3;invalid_start(&o);
    o=base;o.disposition=CKFJR_ADOPT_HELD;invalid_start(&o);
    REQUIRE(entries("")==0);context_close(&c);
    result("malformed-options","18 malformed requests clear output and create no filesystem entries");
}
static void parent_lifetime(void) {
    Context c;context_open(&c,0);char child[]="owned-\xc3\xa9";
    ckfjr_root *root=root_start(c.parent,child,CKFJR_PROVISION_CHILD);
    context_close(&c);memset(child,'X',sizeof(child)-1);
    ckfjr_snapshot_v1 ready=root_ready(root);REQUIRE(ready.directory_creates==1);
    struct stat st;char p[FIXTURE_PATH_MAX];path(p,"owned-\xc3\xa9");
    REQUIRE(lstat(p,&st)==0 && S_ISDIR(st.st_mode) && st.st_uid==geteuid() && (st.st_mode&07777)==0700);
    ckfjr_root *alias=NULL;REQUIRE(ckfjr_retain_v1(root,&alias)==CKFE_API_OK && alias);ckfjr_release(root);root=alias;
    ready=root_ready(root);REQUIRE(!ready.worker_drained);
    ckfjr_snapshot_v1 bad;ckfjr_snapshot_init_v1(&bad);bad.version=0;
    REQUIRE(ckfjr_poll_v1(root,&bad)==CKFE_API_INVALID_ARGUMENT);ckfjr_snapshot_init_v1(&bad);--bad.struct_size;
    REQUIRE(ckfjr_poll_v1(root,&bad)==CKFE_API_INVALID_ARGUMENT && ckfjr_poll_v1(root,NULL)==CKFE_API_INVALID_ARGUMENT);
    REQUIRE(ckfjr_retain_v1(root,NULL)==CKFE_API_INVALID_ARGUMENT && ckfjr_wait_v1(root,1001)==CKFE_API_INVALID_ARGUMENT);
    root_finish(root,CKFJR_COMPLETE);ckfjr_release(root);
    result("retained-parent-and-request","READY after parent/engine destruction and caller buffer overwrite; retained alias finishes COMPLETE and drained");
}
static void held_adoption(void) {
    Context c;context_open(&c,0);ckfjr_root *root=root_start(c.parent,NULL,CKFJR_ADOPT_HELD);
    context_close(&c);ckfjr_snapshot_v1 ready=root_ready(root);REQUIRE(!ready.directory_creates);
    root_finish(root,CKFJR_COMPLETE);ckfjr_release(root);
    result("adopt-held","empty child adopts held private directory with barriers and COMPLETE/drained finalization");
}
static void namespace_substitution(void) {
    Context c;context_open(&c,0);directory("journals");
    ckfjr_root *old=root_start(c.parent,"journals",CKFJR_ADOPT_CHILD);ckfjr_snapshot_v1 original=root_ready(old);
    char a[FIXTURE_PATH_MAX],b[FIXTURE_PATH_MAX];struct stat before,after;path(a,"journals");path(b,"held-journals");
    REQUIRE(lstat(a,&before)==0 && rename(a,b)==0);directory("journals");put_file("journals/sentinel","replacement stays intact\n");
    REQUIRE(lstat(a,&after)==0 && (before.st_dev!=after.st_dev || before.st_ino!=after.st_ino));
    ckfjr_root *replacement=root_start(c.parent,"journals",CKFJR_ADOPT_CHILD);ckfjr_snapshot_v1 fresh=root_ready(replacement);
    REQUIRE(original.identity_scheme==fresh.identity_scheme && (memcmp(original.volume,fresh.volume,16) || memcmp(original.object,fresh.object,16)));
    ckfjr_snapshot_v1 current;ckfjr_snapshot_init_v1(&current);REQUIRE(ckfjr_poll_v1(old,&current)==CKFE_API_OK);
    REQUIRE(!memcmp(original.volume,current.volume,16) && !memcmp(original.object,current.object,16));
    root_finish(replacement,CKFJR_COMPLETE);ckfjr_release(replacement);
    ckfjr_snapshot_v1 failed=root_finish(old,CKFJR_FAILED);
    REQUIRE(failed.failure_domain!=CKFE_ERROR_NONE && failed.failure_operation[0] && failed.recovery_required);
    REQUIRE(!memcmp(original.object,failed.object,16));ckfjr_release(old);context_close(&c);
    expect_file("journals/sentinel","replacement stays intact\n");REQUIRE(entries("journals")==1 && entries("held-journals")==0);
    result("namespace-substitution","distinct replacement identity; old Root identity retained, finish FAILED/drained with recovery error; replacement untouched");
}
static void copy_consumer(void) {
    Context c;context_open(&c,1);ckfjr_root *root=root_start(c.parent,"journals",CKFJR_PROVISION_CHILD);root_ready(root);
    char hint[FIXTURE_PATH_MAX];path(hint,"must-not-resolve/journals");ckfet_options_v1 o;options(&o,CKFSP_COPY,hint);
    ckfet_job *job=(ckfet_job *)(uintptr_t)1;ckfet_options_v1 bad=o;bad.reserved=1;
    REQUIRE(ckfet_start_with_journal_root_v1(c.source,c.target,&bad,root,&job,&c.error)==CKFE_API_INVALID_ARGUMENT && !job);
    REQUIRE(ckfet_start_with_journal_root_v1(c.source,c.target,&o,root,&job,&c.error)==CKFE_API_OK && job);
    ckfet_snapshot_v1 view=tree_wait(job,0);
    if(view.state!=CKFET_AWAITING_REVIEW)fprintf(stderr,"Copy inventory rejected: %u %u/%u/%lld\n",view.state,view.failure_state,view.failure_domain,(long long)view.failure_code);
    REQUIRE(view.state==CKFET_AWAITING_REVIEW && view.plan_generation);expect_no_hint();
    double start=now();REQUIRE(ckfjr_finish_v1(root)==CKFE_API_OK);double elapsed=now()-start;REQUIRE(elapsed<.5);
    uint32_t drained=1;REQUIRE(ckfjr_worker_drained_v1(root,&drained)==CKFE_API_OK && !drained);
    ckfjr_snapshot_v1 finishing;ckfjr_snapshot_init_v1(&finishing);REQUIRE(ckfjr_poll_v1(root,&finishing)==CKFE_API_OK && finishing.state==CKFJR_FINISHING);
    REQUIRE(ckfjr_wait_v1(root,30)==CKFE_API_OK);drained=1;REQUIRE(ckfjr_worker_drained_v1(root,&drained)==CKFE_API_OK && !drained);
    ckfet_job *refused=(ckfet_job *)(uintptr_t)1;
    REQUIRE(ckfet_start_with_journal_root_v1(c.source,c.target,&o,root,&refused,&c.error)==CKFE_API_NOT_READY && !refused);
    ckfjr_root *alias=(ckfjr_root *)(uintptr_t)1;REQUIRE(ckfjr_retain_v1(root,&alias)==CKFE_API_INVALID_ARGUMENT && !alias);
    context_close(&c);tree_cancel(job);
    ckfjr_snapshot_v1 final=root_wait(root,1);REQUIRE(final.state==CKFJR_COMPLETE && final.worker_drained);
    ckfet_row_v1 row;ckfet_page_v1 page;
    REQUIRE(ckfet_page_v1_get(job,view.plan_generation,0,&row,1,&page)==CKFE_API_OK && page.row_count==1);
    ckfet_snapshot_v1 terminal_view;REQUIRE(ckfet_poll_v1(job,&terminal_view)==CKFE_API_OK && terminal_view.state==CKFET_CANCELLED);
    ckfjr_release(root);ckfet_release(job);expect_no_hint();
    expect_file("source/item","source is unchanged\n");REQUIRE(entries("target")==0 && entries("journals")==0);
    printf("MEASURE root_finish_seconds %.9f\n",elapsed);
    result("copy-consumer-cached-terminal","real Copy acquisition with nonexistent hint; Root finish nonblocking and waits for consumer; tree CANCELLED/drained, Root COMPLETE while cached tree handle remains readable; no copy executed");
}
static void compare_independence(void) {
    Context c;context_open(&c,1);ckfjr_root *root=root_start(c.parent,"journals",CKFJR_PROVISION_CHILD);root_ready(root);
    char hint[FIXTURE_PATH_MAX];path(hint,"must-not-resolve/journals");ckfet_options_v1 o;options(&o,CKFSP_COMPARE,hint);
    ckfet_job *job=NULL;REQUIRE(ckfet_start_with_journal_root_v1(c.source,c.target,&o,root,&job,&c.error)==CKFE_API_OK && job);
    REQUIRE(tree_wait(job,0).state==CKFET_AWAITING_REVIEW);root_finish(root,CKFJR_COMPLETE);
    REQUIRE(tree_wait(job,0).state==CKFET_AWAITING_REVIEW);ckfjr_release(root);context_close(&c);
    tree_cancel(job);ckfet_release(job);expect_no_hint();REQUIRE(entries("journals")==0 && entries("target")==0);
    result("compare-does-not-own-mutation-root","Compare leaves Root free to finish while tree awaits review; zero operation ID and bogus hint are ignored, not evidence of journal routing");
}
static void immediate_cancel(void) {
    Context c;context_open(&c,0);ckfjr_root *root=root_start(c.parent,"cancelled-root",CKFJR_PROVISION_CHILD);context_close(&c);
    double start=now();REQUIRE(ckfjr_cancel_v1(root)==CKFE_API_OK);REQUIRE(now()-start<.5);
    ckfjr_snapshot_v1 final=root_wait(root,1);
    REQUIRE(final.state==CKFJR_CANCELLED || final.state==CKFJR_COMPLETE);
    if(final.state==CKFJR_CANCELLED)REQUIRE(final.failure_domain!=CKFE_ERROR_NONE);
    printf("OBSERVE immediate_cancel_terminal %u recovery_required %u\n",final.state,final.recovery_required);
    ckfjr_release(root);
    result("cancel-preparation-race","immediate cancel reaches explicit CANCELLED or already-prepared COMPLETE with worker drained; actual terminal state recorded");
}
/* Snapshot the actual fixture, not the engine's inventory: a refused operation
 * must preserve every existing name, identity, mode, owner and file byte. No
 * journal-looking file in these fixtures is execution/recovery authority. */
typedef struct { uint64_t hash, names, bytes; } FixtureMark;
static void mark_bytes(FixtureMark *mark,const void *data,size_t size) {
    const unsigned char *p=data;
    for(size_t i=0;i<size;++i) {mark->hash^=p[i];mark->hash*=UINT64_C(1099511628211);}
}
static void mark_path(FixtureMark *mark,const char *relative,unsigned depth) {
    REQUIRE(depth<16);char full[FIXTURE_PATH_MAX];path(full,relative);
    struct stat st;REQUIRE(lstat(full,&st)==0);++mark->names;
    mark_bytes(mark,relative,strlen(relative)+1);
    mark_bytes(mark,&st.st_dev,sizeof(st.st_dev));mark_bytes(mark,&st.st_ino,sizeof(st.st_ino));
    mark_bytes(mark,&st.st_mode,sizeof(st.st_mode));mark_bytes(mark,&st.st_uid,sizeof(st.st_uid));
    mark_bytes(mark,&st.st_gid,sizeof(st.st_gid));
    if(S_ISDIR(st.st_mode)) {
        struct dirent **list=NULL;int count=scandir(full,&list,NULL,alphasort);REQUIRE(count>=0 && count<64);
        for(int i=0;i<count;++i) {
            const char *name=list[i]->d_name;
            if(strcmp(name,".") && strcmp(name,"..")) {
                char child[FIXTURE_PATH_MAX];int n=snprintf(child,sizeof(child),"%s%s%s",relative,*relative?"/":"",name);
                REQUIRE(n>0 && n<(int)sizeof(child));mark_path(mark,child,depth+1);
            }
            free(list[i]);
        }
        free(list);
    } else if(S_ISREG(st.st_mode)) {
        mark_bytes(mark,&st.st_size,sizeof(st.st_size));
        int fd=open(full,O_RDONLY|O_NOFOLLOW|O_CLOEXEC);REQUIRE(fd>=0);char bytes[256];ssize_t n;
        while((n=read(fd,bytes,sizeof(bytes)))>0) {mark->bytes+=(uint64_t)n;REQUIRE(mark->bytes<65536);mark_bytes(mark,bytes,(size_t)n);}
        REQUIRE(n==0 && close(fd)==0);
    } else {
        REQUIRE(S_ISLNK(st.st_mode));char bytes[FIXTURE_PATH_MAX];ssize_t n=readlink(full,bytes,sizeof(bytes));
        REQUIRE(n>0 && n<(ssize_t)sizeof(bytes));mark_bytes(mark,bytes,(size_t)n);
    }
}
static FixtureMark fixture_mark(void) {
    FixtureMark mark={UINT64_C(14695981039346656037),0,0};mark_path(&mark,"",0);return mark;
}
static ckfe_directory *open_directory(Context *c,const char *relative,int follow) {
    char full[FIXTURE_PATH_MAX];path(full,relative);ckfe_directory *out=NULL;
    REQUIRE(ckfe_directory_open_utf8(c->engine,full,follow,&out,&c->error)==CKFE_API_OK && out);return out;
}
static ckfe_entry *open_scan(Context *c,const char *relative) {
    char copy[FIXTURE_PATH_MAX];REQUIRE(strlen(relative)<sizeof(copy));strcpy(copy,relative);
    char *slash=strrchr(copy,'/');ckfe_directory *parent=c->parent;
    if(slash) {*slash=0;parent=open_directory(c,copy,0);}
    ckfe_entry *entry=NULL;
    REQUIRE(ckfe_entry_open_utf8(parent,slash?slash+1:copy,&entry,&c->error)==CKFE_API_OK && entry);
    if(parent!=c->parent)ckfe_directory_destroy(parent);
    return entry;
}
static void observe_overlap_plan(ckfet_job *job,const ckfet_snapshot_v1 *view) {
    if(!view->plan_generation)return;
    ckfet_row_v1 rows[32];ckfet_page_v1 page;
    ckfe_api_status api=ckfet_page_v1_get(job,view->plan_generation,0,rows,32,&page);
    printf("COUNTEREXAMPLE page_api=%u",api);
    if(api==CKFE_API_OK) {
        printf(" total_rows=%llu",(unsigned long long)page.total_rows);
        for(uint64_t i=0;i<page.row_count;++i) {
            char name[256]={0};uint64_t needed=0;uint32_t encoding=0;
            ckfe_api_status name_api=ckfet_native_copy_v1(job,view->plan_generation,rows[i].row_id,
                CKFET_NATIVE_COMPONENT,0,name,sizeof(name)-1,&needed,&encoding);
            printf(" row[%llu]={action:%u,name_api:%u,name:",(unsigned long long)i,rows[i].action,name_api);
            if(name_api==CKFE_API_OK && needed<sizeof(name)) {
                /* ASCII hex output retains exact fixture component bytes. */
                for(uint64_t j=0;j<needed;++j)printf("%02x",(unsigned char)name[j]);
            }
            putchar('}');
        }
    }
    putchar('\n');
}
/* Root/scan topology is checked through held native identities. These
 * cases deliberately supply the same nonexistent, out-of-scope hint.
 * Static overlap requires typed UNSUPPORTED/no plan. Namespace substitution
 * first invalidates Root membership: only the typed stale-Root refusal is
 * accepted there, not evidence of positive overlap detection. */
static int stale_root_fact(uint32_t state,uint32_t domain,int64_t code) {
    return state==CKFE_OBSERVATION_CHANGED && domain==CKFE_ERROR_ADAPTER &&
        (code==CKFE_ADAPTER_METADATA_CHANGED || code==CKFE_ADAPTER_PLAN_DECISION_STALE);
}
static int unsafe_topology_fact(uint32_t state,uint32_t domain,int64_t code) {
    return state==CKFE_OBSERVATION_UNSUPPORTED && domain==CKFE_ERROR_ADAPTER &&
        code==CKFE_ADAPTER_PLAN_TOPOLOGY_UNSAFE;
}
static void overlap_refusal(const char *name) {
    Context c;context_open(&c,0);directory("source");directory("target");
    const char *source="source",*target="target",*root_name="private-native",*parent_name="source";
    int alias=!strcmp(name,"overlap-alias"),substitution=!strcmp(name,"overlap-substitution");
    int cross_engine=!strcmp(name,"overlap-cross-engine");Context scan_context;
    if(!strcmp(name,"overlap-root-under-target"))parent_name="target";
    else if(!strcmp(name,"overlap-source-under-root") || !strcmp(name,"overlap-target-under-root")) {
        directory("journals");root_name="journals";parent_name="";
        if(!strcmp(name,"overlap-source-under-root")) {directory("journals/source");source="journals/source";}
        else {directory("journals/target");target="journals/target";}
    } else if(!strcmp(name,"overlap-root-equals-source")) {root_name="source";parent_name="";}
    else if(!strcmp(name,"overlap-root-equals-target")) {root_name="target";parent_name="";}
    char root_relative[FIXTURE_PATH_MAX];int n=snprintf(root_relative,sizeof(root_relative),"%s%s%s",parent_name,*parent_name?"/":"",root_name);
    REQUIRE(n>0 && n<(int)sizeof(root_relative));
    if(*parent_name)directory(root_relative);
    if(alias) {
        char link[FIXTURE_PATH_MAX];path(link,"source-alias");REQUIRE(symlink("source",link)==0);
        parent_name="source-alias";
    }
    ckfe_directory *root_parent=*parent_name?open_directory(&c,parent_name,alias):c.parent;
    ckfjr_root *root=root_start(root_parent,root_name,CKFJR_ADOPT_CHILD);
    ckfjr_snapshot_v1 original_root=root_ready(root);
    if(root_parent!=c.parent)ckfe_directory_destroy(root_parent);
    char prior[FIXTURE_PATH_MAX],item[FIXTURE_PATH_MAX];
    n=snprintf(prior,sizeof(prior),"%s/prior-sentinel",root_relative);REQUIRE(n>0 && n<(int)sizeof(prior));
    put_file(prior,"prior private state must survive\n");
    n=snprintf(item,sizeof(item),"%s/item",source);REQUIRE(n>0 && n<(int)sizeof(item));put_file(item,"source is unchanged\n");
    Context *scan_owner=&c;
    if(cross_engine) {context_open(&scan_context,0);scan_owner=&scan_context;}
    c.source=open_scan(scan_owner,source);c.target=open_scan(scan_owner,target);
    if(substitution) {
        char old[FIXTURE_PATH_MAX],held[FIXTURE_PATH_MAX];path(old,root_relative);path(held,"source/held-private");
        REQUIRE(rename(old,held)==0);directory(root_relative);
        put_file("source/private-native/replacement-sentinel","replacement namespace stays intact\n");
        strcpy(prior,"source/held-private/prior-sentinel");
    }
    FixtureMark before=fixture_mark();char hint[FIXTURE_PATH_MAX];path(hint,"must-not-resolve/not-the-root");
    ckfet_options_v1 o;options(&o,CKFSP_COPY,hint);ckfet_job *job=NULL;
    ckfe_api_status api=ckfet_start_with_journal_root_v1(c.source,c.target,&o,root,&job,&c.error);
    unsigned admission_state=c.error.state;
    int typed=api!=CKFE_API_OK && !job && (substitution ?
        stale_root_fact(c.error.state,c.error.domain,c.error.code) : unsafe_topology_fact(c.error.state,c.error.domain,c.error.code));
    ckfet_snapshot_v1 view={0},cached={0};
    if(job) {
        view=tree_wait(job,0);observe_overlap_plan(job,&view);
        typed=api==CKFE_API_OK && view.state==CKFET_FAILED && (substitution ?
            stale_root_fact(view.failure_state,view.failure_domain,view.failure_code) : unsafe_topology_fact(view.failure_state,view.failure_domain,view.failure_code)) &&
            !view.plan_generation && !view.receipt_id;
        if(view.state<CKFET_COMPLETE)ckfet_request_cancel(job);
        cached=tree_wait(job,1);
        /* Recheck final outcome after native teardown; no receipt or plan may
         * appear during the transition from terminal publication to drain. */
        typed=typed && cached.state==CKFET_FAILED && (substitution ?
            stale_root_fact(cached.failure_state,cached.failure_domain,cached.failure_code) : unsafe_topology_fact(cached.failure_state,cached.failure_domain,cached.failure_code)) &&
            !cached.plan_generation && !cached.receipt_id && !cached.completed_items && !cached.copied_bytes;
    }
    printf("OBSERVE overlap=%s api=%u admission_state=%u tree_state=%u failure=%u/%u/%lld generation=%llu receipt=%llu typed_refusal=%d\n",
        name,api,admission_state,view.state,view.failure_state,view.failure_domain,(long long)view.failure_code,
        (unsigned long long)view.plan_generation,(unsigned long long)view.receipt_id,typed);
    ckfjr_snapshot_v1 final_root=root_finish(root,substitution?CKFJR_FAILED:CKFJR_COMPLETE);
    if(substitution) {
        REQUIRE(final_root.recovery_required && stale_root_fact(final_root.failure_state,final_root.failure_domain,final_root.failure_code));
        REQUIRE(final_root.identity_scheme==original_root.identity_scheme &&
            !memcmp(final_root.volume,original_root.volume,16) && !memcmp(final_root.object,original_root.object,16));
    }
    if(job) {
        ckfet_snapshot_v1 retained;REQUIRE(ckfet_poll_v1(job,&retained)==CKFE_API_OK);
        REQUIRE(retained.state==cached.state && retained.plan_generation==cached.plan_generation && retained.receipt_id==cached.receipt_id);
        printf("OBSERVE terminal_handle_queryable_after_root_finish=1 state=%u\n",retained.state);
        ckfet_release(job);
    }
    ckfjr_release(root);context_close(&c);expect_no_hint();
    if(cross_engine)context_close(&scan_context);
    expect_file(prior,"prior private state must survive\n");expect_file(item,"source is unchanged\n");
    if(substitution)expect_file("source/private-native/replacement-sentinel","replacement namespace stays intact\n");
    FixtureMark after=fixture_mark();int unchanged=before.hash==after.hash && before.names==after.names && before.bytes==after.bytes;
    printf("OBSERVE fixture_unchanged=%d names=%llu bytes=%llu before=%016llx after=%016llx execute_calls=0\n",unchanged,
        (unsigned long long)after.names,(unsigned long long)after.bytes,(unsigned long long)before.hash,(unsigned long long)after.hash);
    REQUIRE(unchanged);
    if(!typed) {
        printf("RESULT {\"case\":\"%s\",\"status\":\"FAIL\",\"detail\":\"%s; drained with zero execute calls\"}\n",name,
            substitution?"substituted Root did not produce the typed stale-Root refusal with no plan":
            "active private Root overlaps scan authority but exact UNSUPPORTED/ADAPTER/PLAN_TOPOLOGY_UNSAFE with no plan was not met");
        exit(1);
    }
    result(name,substitution?
        "typed stale-Root refusal, not positive overlap detection; no plan; Root FAILED/recovery with original identity; fixtures unchanged and terminal handle queryable after Root drain":
        "native private Root overlap refused with exact UNSUPPORTED/ADAPTER/PLAN_TOPOLOGY_UNSAFE and no plan; trees/private state unchanged; workers drained and terminal handle retained through Root finish");
}
static int component_is(ckfet_job *job,uint64_t generation,uint64_t row,uint64_t index,const char *expected) {
    char name[128];uint64_t bytes=0;uint32_t encoding=0;
    REQUIRE(ckfet_native_copy_v1(job,generation,row,CKFET_NATIVE_COMPONENT,index,name,sizeof(name),&bytes,&encoding)==CKFE_API_OK);
    return encoding==CKFET_POSIX_BYTES && bytes==strlen(expected) && !memcmp(name,expected,(size_t)bytes);
}
static void same_basename(void) {
    Context c;context_open(&c,1);directory("source/private-native");directory("private-native");
    put_file("source/private-native/ordinary-data","ordinary directory is not private state\n");
    put_file("private-native/prior-sentinel","prior private state must survive\n");
    ckfjr_root *root=root_start(c.parent,"private-native",CKFJR_ADOPT_CHILD);root_ready(root);
    char a[FIXTURE_PATH_MAX],b[FIXTURE_PATH_MAX];struct stat actual,unrelated;
    path(a,"private-native");path(b,"source/private-native");
    REQUIRE(lstat(a,&actual)==0 && lstat(b,&unrelated)==0 &&
        (actual.st_dev!=unrelated.st_dev || actual.st_ino!=unrelated.st_ino));
    FixtureMark before=fixture_mark();char hint[FIXTURE_PATH_MAX];path(hint,"must-not-resolve/not-the-root");
    ckfet_options_v1 o;options(&o,CKFSP_COPY,hint);ckfet_job *job=NULL;
    REQUIRE(ckfet_start_with_journal_root_v1(c.source,c.target,&o,root,&job,&c.error)==CKFE_API_OK && job);
    ckfet_snapshot_v1 view=tree_wait(job,0);
    REQUIRE(view.state==CKFET_AWAITING_REVIEW && view.plan_generation && !view.receipt_id);
    ckfet_row_v1 rows[8];ckfet_page_v1 page;
    REQUIRE(ckfet_page_v1_get(job,view.plan_generation,0,rows,8,&page)==CKFE_API_OK && page.row_count==3 && page.total_rows==3 && !page.has_next);
    unsigned directory_seen=0,child_seen=0,item_seen=0;
    for(uint64_t i=0;i<page.row_count;++i) {
        if(component_is(job,view.plan_generation,rows[i].row_id,0,"private-native")) {
            if(rows[i].component_count==1 && rows[i].action==CKFET_CREATE_DIRECTORY)++directory_seen;
            if(rows[i].component_count==2 && rows[i].action==CKFET_COPY &&
                component_is(job,view.plan_generation,rows[i].row_id,1,"ordinary-data"))++child_seen;
        } else if(rows[i].component_count==1 && rows[i].action==CKFET_COPY &&
            component_is(job,view.plan_generation,rows[i].row_id,0,"item"))++item_seen;
    }
    REQUIRE(directory_seen==1 && child_seen==1 && item_seen==1);
    tree_cancel(job);ckfet_snapshot_v1 terminal=tree_wait(job,1);root_finish(root,CKFJR_COMPLETE);
    ckfet_snapshot_v1 retained;REQUIRE(ckfet_poll_v1(job,&retained)==CKFE_API_OK && retained.state==CKFET_CANCELLED &&
        retained.plan_generation==terminal.plan_generation && !retained.completed_items && !retained.copied_bytes);
    ckfet_release(job);ckfjr_release(root);context_close(&c);expect_no_hint();
    expect_file("source/item","source is unchanged\n");
    expect_file("source/private-native/ordinary-data","ordinary directory is not private state\n");
    expect_file("private-native/prior-sentinel","prior private state must survive\n");REQUIRE(entries("target")==0);
    FixtureMark after=fixture_mark();REQUIRE(before.hash==after.hash && before.names==after.names && before.bytes==after.bytes);
    printf("OBSERVE same_basename_distinct_native_identity=1 directory_and_child_in_plan=1 fixture_unchanged=1 terminal_handle_queryable_after_root_finish=1 execute_calls=0\n");
    result("same-basename","unrelated same-basename directory and its child remain in AwaitReview plan; actual Root outside both scans; fixtures unchanged; tree cancelled/drained and Root COMPLETE/drained");
}
int main(int argc,char **argv) {
    REQUIRE(argc==3);fixture=argv[2];REQUIRE(fixture[0]=='/');
    REQUIRE(ckfe_abi_version_major()==0 && ckfe_abi_version_minor()>=4);
    printf("ABI %u.%u\n",ckfe_abi_version_major(),ckfe_abi_version_minor());
#ifdef __APPLE__
    int loaded=0;
    for(uint32_t i=0;i<_dyld_image_count();++i) {
        const char *name=_dyld_get_image_name(i);
        if(name && strstr(name,"libck-core-fs-lib")){printf("LIBRARY %s\n",name);loaded=1;}
    }
    REQUIRE(loaded);
#endif
    if(!strcmp(argv[1],"initializers"))initializers();
    else if(!strcmp(argv[1],"malformed"))malformed_options();
    else if(!strcmp(argv[1],"parent-lifetime"))parent_lifetime();
    else if(!strcmp(argv[1],"adopt-held"))held_adoption();
    else if(!strcmp(argv[1],"namespace-substitution"))namespace_substitution();
    else if(!strcmp(argv[1],"copy-consumer"))copy_consumer();
    else if(!strcmp(argv[1],"compare-independence"))compare_independence();
    else if(!strcmp(argv[1],"cancel"))immediate_cancel();
    else if(!strcmp(argv[1],"same-basename"))same_basename();
    else if(!strcmp(argv[1],"overlap-root-under-source") || !strcmp(argv[1],"overlap-root-under-target") ||
            !strcmp(argv[1],"overlap-source-under-root") || !strcmp(argv[1],"overlap-target-under-root") ||
            !strcmp(argv[1],"overlap-root-equals-source") || !strcmp(argv[1],"overlap-root-equals-target") ||
            !strcmp(argv[1],"overlap-alias") || !strcmp(argv[1],"overlap-substitution") ||
            !strcmp(argv[1],"overlap-cross-engine"))overlap_refusal(argv[1]);
    else {fprintf(stderr,"Unknown case: %s\n",argv[1]);return 2;}
    return 0;
}
