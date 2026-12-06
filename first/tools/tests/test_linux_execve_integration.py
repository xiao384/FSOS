"""Run linux.c's execve branch and FD ownership helpers with the real argv copier."""
import shutil
import unittest

from test_gui_framework import ROOT, run_c


def implementation():
    source = (ROOT / "kernel/core/linux.c").read_text(encoding="utf-8")
    contexts = source[source.index("#define LINUX_MAX_PROCS"):source.index("// ---------------- 加载")]
    start = source.index("case 59: {", source.index("uint64_t linux_syscall("))
    branch = source[start:source.index("case 12: {", start)]
    return contexts + "\nstatic uint64_t call(uint64_t num,uint64_t a1,uint64_t a2,uint64_t a3){switch(num){" + branch + "default:return -38;}}\n"


ADAPTER = r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include "linux.h"
#include "linux_socket.h"
#include "linux_blob.h"
#include "linux_exec_args.h"
#define LINUX_BASE 0x28000000ULL
#define MMAP_BASE 0x30000000ULL
static uint64_t frame[3],g_syscall_kernel_rsp,tls_seen;
/* execve 分支消费的 TLS fs_base (生产代码由 linux_image_build_blob_ex 设置) */
static uint64_t g_pending_tls_fs_base;
static int current=1,open_calls,blob_closes,build_calls,switched,replaced,tls_calls;
static int open_error,build_error,path_error,closed[64],socket_closed;
static char path_seen[256],cwd_seen[256],argv_seen[9][201],env_seen[16][221];
static int argc_seen,envc_seen;
static struct { uintptr_t start; size_t length; } ranges[64];
static unsigned range_count;
static void user_range(const void* ptr,size_t length){
 assert(range_count<64);ranges[range_count].start=(uintptr_t)ptr;ranges[range_count++].length=length;
}
int copy_from_user(void* dst,const void* src,unsigned long size){
 uintptr_t start=(uintptr_t)src;
 if(start>(uintptr_t)-1-size)return -1;
 for(unsigned i=0;i<range_count;i++){
  uintptr_t base=ranges[i].start;
  if(start>=base&&start-base<=ranges[i].length&&size<=ranges[i].length-(start-base)){
   memcpy(dst,src,size);return 0;
  }
 }
 return -1;
}
long strnlen_user(const char* s,unsigned long max){
 for(unsigned long i=0;i<max;i++){
  if((uintptr_t)s>(uintptr_t)-1-i)return -1;
  char ch;if(copy_from_user(&ch,(const void*)((uintptr_t)s+i),1))return -1;
  if(!ch)return (long)i;
 }
 return -1;
}
int sched_current_pid(void){return current;}
int sched_is_dead(int pid){(void)pid;return 0;}
int sched_terminate(int pid){(void)pid;return 0;}
int lm_strlen(const char*s){return (int)strlen(s);}
void lm_strcpy_cap(char*d,const char*s,int n){strncpy(d,s,n-1);d[n-1]=0;}
int lm_path_abs(const char* cwd,const char* path,char* out,int cap){
 strcpy(cwd_seen,cwd);if(path_error)return -1;
 assert(path[0]=='/'&&(int)strlen(path)<cap);strcpy(out,path);return 0;
}
void linux_console_exit(int a,int b,const char*c,int d){(void)a;(void)b;(void)c;(void)d;}
int linux_console_poll_events(int owner,int events){(void)owner;return events&4;}
int vfs_close(int fd){assert(blob_closes==1&&build_calls==1&&!build_error);assert(fd>=0&&fd<64);closed[fd]++;return 0;}
void linux_socket_close(int fd){assert(fd==-LINUX_FD_SOCKET_BASE);socket_closed++;}
int linux_blob_open(const char* path,linux_blob_t* out){
 open_calls++;strcpy(path_seen,path);if(open_error)return open_error;
 memset(out,0,sizeof(*out));out->kind=LINUX_BLOB_MEM;out->size=8192;return 0;
}
void linux_blob_close(linux_blob_t* blob){assert(blob->kind==LINUX_BLOB_MEM);blob_closes++;blob->kind=LINUX_BLOB_NONE;}
static int linux_image_build_blob_ex(linux_blob_t* blob,const char*const* argv,
 const char*const* envp,int envc,uint64_t* pml4,uint64_t* entry,uint64_t* rsp){
 assert(blob->kind==LINUX_BLOB_MEM);build_calls++;
 assert(argv&&envp&&envc>=0&&envc<=15); /* Empty execve environment stays explicit. */
 const char* slot;
 assert(copy_from_user(&slot,argv,sizeof(slot))==-1);
 assert(copy_from_user(&slot,envp,sizeof(slot))==-1);
 argc_seen=0;while(argv[argc_seen]){
  char probe;assert(copy_from_user(&probe,argv[argc_seen],1)==-1);
  assert(argc_seen<8);strcpy(argv_seen[argc_seen],argv[argc_seen]);argc_seen++;
 }
 envc_seen=envc;
 for(int i=0;i<envc;i++){
  char probe;assert(envp[i]&&copy_from_user(&probe,envp[i],1)==-1);
  strcpy(env_seen[i],envp[i]);
 }
 assert(!envp[envc]);
 if(build_error)return build_error;
 *pml4=0x5000;*entry=0x28000400;*rsp=0x3ffff000;return 0;
}
void paging_switch(uint64_t pml4){assert(pml4==0x5000&&build_calls==1&&blob_closes==1);switched++;}
void sched_replace_current_image(uint64_t pml4,uint64_t entry,uint64_t rsp){
 assert(switched==1&&pml4==0x5000&&entry==0x28000400&&rsp==0x3ffff000);replaced++;
}
void sched_set_fs_base(uint64_t base){assert(replaced==1);tls_calls++;tls_seen=base;}
'''


SETUP = r'''
static uint64_t ptr(const void*p){return (uint64_t)(uintptr_t)p;}
static char executable[]="/bin/sh";
static linux_ctx_t* init(void){
 memset(g_ctx,0,sizeof(g_ctx));memset(g_pipes,0,sizeof(g_pipes));
 memset(closed,0,sizeof(closed));memset(argv_seen,0,sizeof(argv_seen));memset(env_seen,0,sizeof(env_seen));
 open_calls=blob_closes=build_calls=switched=replaced=tls_calls=socket_closed=0;
 open_error=build_error=path_error=0;range_count=0;argc_seen=envc_seen=0;
 frame[0]=0x28000100;frame[1]=0x202;frame[2]=0x3fffe000;g_syscall_kernel_rsp=ptr(frame+3);tls_seen=0x2abc0000;
 linux_ctx_t*ctx=ctx_reserve();ctx->pid=1;ctx->ppid=8;ctx->tty_owner=42;
 strcpy(ctx->cwd,"/home/user");ctx->brk=0x28500000;ctx->mmap_next=0x31000000;
 ctx->fds[3]=11;ctx->fd_flags[3]=1;ctx->fd_status[3]=2;
 ctx->fds[4]=12;ctx->fd_flags[4]=0;ctx->fd_status[4]=0x800;
 user_range(executable,sizeof(executable));return ctx;
}
static void assert_unchanged(const linux_ctx_t*ctx,const linux_ctx_t*saved){
 assert(!memcmp(ctx,saved,sizeof(*ctx)));assert(!switched&&!replaced&&!tls_calls);
 assert(frame[0]==0x28000100&&frame[1]==0x202&&frame[2]==0x3fffe000);
 assert(tls_seen==0x2abc0000&&!socket_closed);
 for(int f=0;f<64;f++)assert(!closed[f]);
}
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestLinuxExecveIntegration(unittest.TestCase):
    def check(self, body):
        run_c(ADAPTER + implementation() + SETUP + "\nint main(void){" + body + "return 0;}",
              ["kernel/core/linux_exec_args.c"], stub_gfx=False)

    def test_success_passes_copied_arguments_environment_and_preserves_process_identity(self):
        self.check(r'''
 linux_ctx_t*ctx=init();
 char a0[]="sh",a1[]="-c",a2[]="printf '%s' \"$VALUE\"",e0[]="VALUE=a b=c",e1[]="PATH=/bin";
 const char*av[]={a0,a1,a2,0};const char*ev[]={e0,e1,0};
 user_range(a0,sizeof(a0));user_range(a1,sizeof(a1));user_range(a2,sizeof(a2));
 user_range(e0,sizeof(e0));user_range(e1,sizeof(e1));user_range(av,sizeof(av));user_range(ev,sizeof(ev));
 assert(call(59,ptr(executable),ptr(av),ptr(ev))==0);
 assert(argc_seen==3&&!strcmp(argv_seen[0],"sh")&&!strcmp(argv_seen[2],a2));
 assert(envc_seen==2&&!strcmp(env_seen[0],"VALUE=a b=c")&&!strcmp(env_seen[1],"PATH=/bin"));
 assert(!strcmp(path_seen,"/bin/sh")&&!strcmp(cwd_seen,"/home/user"));
 assert(ctx->pid==1&&ctx->ppid==8&&ctx->tty_owner==42&&!strcmp(ctx->cwd,"/home/user"));
 assert(ctx->brk==LINUX_BASE+0x100000&&ctx->mmap_next==MMAP_BASE);
 assert(ctx->fds[3]==LINUX_FD_NONE&&ctx->fd_flags[3]==0&&ctx->fd_status[3]==0&&closed[11]==1);
 assert(ctx->fds[4]==12&&ctx->fd_flags[4]==0&&ctx->fd_status[4]==0x800&&!closed[12]);
 assert(switched==1&&replaced==1&&tls_calls==1&&tls_seen==0);
 assert(frame[0]==0x28000400&&frame[1]==0x202&&frame[2]==0x3ffff000);
''')

    def test_invalid_argument_environment_or_final_slot_never_changes_image(self):
        self.check(r'''
 for(int mode=0;mode<5;mode++){
  linux_ctx_t*ctx=init();linux_ctx_t saved=*ctx;
  char text[]="sh";const char*av[]={text,0};const char*ev[]={(const char*)1,0};
  user_range(text,sizeof(text));user_range(av,mode==3?sizeof(av[0]):sizeof(av));user_range(ev,sizeof(ev));
  uint64_t path=ptr(executable),args=ptr(av),env=0;
  if(mode==0)path=1;
  if(mode==1)args=1;
  if(mode==2)av[0]=(const char*)1;
  if(mode==4)env=ptr(ev);
  assert((int64_t)call(59,path,args,env)==-14);
  assert(!open_calls&&!build_calls&&!blob_closes);assert_unchanged(ctx,&saved);
 }
''')

    def test_count_and_length_overflow_return_e2big_before_open_or_replacement(self):
        self.check(r'''
 for(int mode=0;mode<4;mode++){
  linux_ctx_t*ctx=init();linux_ctx_t saved=*ctx;
  char text[]="x",bigarg[202],bigenv[222];
  memset(bigarg,'x',201);bigarg[201]=0;memset(bigenv,'e',221);bigenv[221]=0;
  const char*av[10]={0};const char*ev[17]={0};
  av[0]=text;
  if(mode==0)for(int i=0;i<9;i++)av[i]=text;
  if(mode==1)for(int i=0;i<16;i++)ev[i]=text;
  if(mode==2)av[0]=bigarg;
  if(mode==3)ev[0]=bigenv;
  user_range(text,sizeof(text));user_range(bigarg,sizeof(bigarg));user_range(bigenv,sizeof(bigenv));
  user_range(av,sizeof(av));user_range(ev,sizeof(ev));
  assert((int64_t)call(59,ptr(executable),ptr(av),ptr(ev))==-7);
  assert(!open_calls&&!build_calls&&!blob_closes);assert_unchanged(ctx,&saved);
 }
''')

    def test_loader_failure_closes_blob_but_retains_cloexec_and_old_memory_state(self):
        self.check(r'''
 for(int mode=0;mode<2;mode++){
  linux_ctx_t*ctx=init();linux_ctx_t saved=*ctx;build_error=mode?-12:-8;
  assert((int64_t)call(59,ptr(executable),0,0)==build_error);
  assert(open_calls==1&&build_calls==1&&blob_closes==1);assert_unchanged(ctx,&saved);
 }
 linux_ctx_t*ctx=init();linux_ctx_t saved=*ctx;open_error=-2;
 assert((int64_t)call(59,ptr(executable),0,0)==-2);
 assert(open_calls==1&&!build_calls&&!blob_closes);assert_unchanged(ctx,&saved);
''')

    def test_success_closes_only_cloexec_slots_and_keeps_shared_underlying_handles(self):
        self.check(r'''
 linux_ctx_t*ctx=init();
 ctx->fds[5]=12;ctx->fd_flags[5]=1;ctx->fd_status[5]=2;
 ctx->fds[6]=LINUX_FD_TTY;ctx->fd_flags[6]=1;
 ctx->fds[7]=-LINUX_FD_SOCKET_BASE;ctx->fd_flags[7]=3;
 ctx->fds[8]=14;ctx->fd_flags[8]=2;
 int rd,wr;assert(pipe_alloc(&rd,&wr)==0);
 ctx->fds[9]=wr;ctx->fd_flags[9]=1;ctx->fds[10]=rd;
 ctx->fds[11]=13;ctx->fd_flags[11]=1;
 linux_ctx_t*other=ctx_reserve();other->pid=2;other->fds[3]=13;
 assert(call(59,ptr(executable),0,0)==0);
 int removed[]={3,5,6,7,9,11};
 for(unsigned i=0;i<sizeof(removed)/sizeof(removed[0]);i++){
  int fd=removed[i];assert(ctx->fds[fd]==LINUX_FD_NONE&&ctx->fd_flags[fd]==0&&ctx->fd_status[fd]==0);
 }
 assert(closed[11]==1&&!closed[12]&&!closed[13]&&!closed[14]&&socket_closed==1);
 assert(ctx->fds[4]==12&&ctx->fds[8]==14&&ctx->fd_flags[8]==2&&ctx->fds[10]==rd);
 assert(other->fds[3]==13&&other->pid==2);
 assert(g_pipes[LINUX_PIPE_IDX(rd)].in_use&&g_pipes[LINUX_PIPE_IDX(rd)].rref==1&&g_pipes[LINUX_PIPE_IDX(rd)].wref==0);
''')

    def test_null_and_empty_environment_do_not_inherit_launcher_defaults(self):
        self.check(r'''
 for(int mode=0;mode<2;mode++){
  init();const char*empty[]={0};user_range(empty,sizeof(empty));
  assert(call(59,ptr(executable),0,mode?ptr(empty):0)==0);
  assert(argc_seen==1&&!strcmp(argv_seen[0],"bin/sh")&&envc_seen==0);
 }
''')


if __name__ == "__main__":
    unittest.main()
