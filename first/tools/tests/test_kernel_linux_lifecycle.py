"""Compile actual Linux context/pipe helpers and syscall branches with host CPU adapters."""
import unittest
from test_gui_framework import ROOT, run_c


def implementation():
    src = (ROOT / 'kernel/core/linux.c').read_text(encoding='utf-8')
    contexts = src[src.index('#define LINUX_MAX_PROCS'):src.index('// ---------------- 加载')]
    cases = []
    for begin, end in [('case 1: {', 'case 2:'), ('case 0: {', 'case 3:'),
                       ('case 22:', 'case 57:'), ('case 57:', 'case 59:'),
                       ('case 16: {', 'case 10:'), ('case 158: {', 'case 218:'),
                       ('case 12: {', 'case 21:'), ('case 84: {', 'case 22:')]:
        start = src.index(begin, src.index('uint64_t linux_syscall('))
        cases.append(src[start:src.index(end, start)])
    # Hardware sleep cannot execute on the host. Unexpected blocking fails the test.
    code = contexts + '\nuint64_t call(uint64_t num,uint64_t a1,uint64_t a2,uint64_t a3,uint64_t a4,uint64_t a5,uint64_t a6){switch(num){' + '\n'.join(cases) + 'default:return -38;}}'
    return code.replace('__asm__ volatile("sti; hlt")', 'test_wait()').replace('__asm__ volatile("sti; hlt; cli" ::: "memory")', 'test_wait()')


ADAPTER = r'''
#include <assert.h>
#include <string.h>
#include "linux.h"
#include "linux_socket.h"
#include "linux_epoll.h"
#include "paging.h"
#define LINUX_IO_MAX 0x100000ULL
#define LINUX_WAIT_MAX_MS 10000u
#define LINUX_BASE 0x28000000ULL
#define MMAP_BASE 0x30000000ULL
#define MMAP_END 0x3E000000ULL
static int current=1,created,fail_create,fail_clone,destroyed;
static uint64_t tls_seen,frame[3]={0x28000000,0,0x30000000};
uint64_t g_syscall_kernel_rsp;
static void *bad_pointer, *readonly_pointer;
static int allocated,mapped,fail_alloc_at,fail_map_at,alloc_calls,map_calls;
int sched_current_pid(void){return current;}
int sched_is_dead(int p){return 0;}
int sched_terminate(int p){return 0;}
int sched_set_fork_state(int p,const uint64_t*t){return 0;}
uint64_t sched_current_pml4(void){return 0x1000;}
uint64_t sched_get_fs_base(void){return 0x28004000;}
void sched_set_fs_base_of(int p,uint64_t base){tls_seen=base;}
void sched_set_fs_base(uint64_t base){tls_seen=base;}
int sched_create_user_thread(uint64_t p,uint64_t r,uint64_t s,const char*n){created++;return fail_create?-1:created+1;}
int sched_create_user_process_ex(uint64_t p,uint64_t r,uint64_t s,const char*n,int l){created++;return fail_create?-1:created+1;}
uint64_t paging_clone_full(void){return fail_clone?0:0x2000;}
void paging_destroy(uint64_t p){destroyed++;}
uint64_t pmm_alloc_frame(void){alloc_calls++;if(alloc_calls==fail_alloc_at)return 0;allocated++;return 0x1000;}
void pmm_free_frame(uint64_t p){allocated--;assert(allocated>=0);}
int paging_map_4k(uint64_t v,uint64_t p,uint64_t f){map_calls++;if(map_calls==fail_map_at)return -1;mapped++;return 0;}
int paging_unmap_4k(uint64_t v){assert(v>=LINUX_BASE+0x100000);mapped--;allocated--;assert(mapped>=0&&allocated>=0);return 0;}
uint32_t get_ticks(void){return 1;}
static void (*wait_hook)(void);
void test_wait(void){assert(wait_hook);wait_hook();}
int uaccess_ok(const void*p,unsigned long n){return p && p!=bad_pointer;}
int uaccess_write_ok(const void*p,unsigned long n){return uaccess_ok(p,n)&&p!=readonly_pointer;}
int copy_to_user(void*d,const void*s,unsigned long n){if(!uaccess_write_ok(d,n))return -1;memcpy(d,s,n);return 0;}
int lm_strlen(const char*s){return (int)strlen(s);}
void lm_strcpy_cap(char*d,const char*s,int n){strncpy(d,s,n-1);d[n-1]=0;}
void linux_console_exit(int a,int b,const char*c,int d){}
int linux_console_write(int o,const char*p,int n){return n;}
int linux_console_read_input(int o,char*p,int n){return 0;}
int linux_console_poll_events(int o,int e){return e&4;}
void lser_putc(char c){assert(!"invalid descriptor leaked to serial");}
void tty_dbg_dump(const char*p,int n){}
void term_tty_out(const char*p,int n){}
int term_tty_in(char*p,int n){return 0;}
int kb_poll(void){return 0;}
int vfs_close(int f){return 0;}
ssize_t vfs_write(int f,const void*p,size_t n){return n;}
ssize_t vfs_read(int f,void*p,size_t n){return 0;}
off_t vfs_lseek(int f,off_t o,int w){return o;}
int lm_copy_path(const char*s,char*d,int n){if(!s)return -1;lm_strcpy_cap(d,s,n);return 0;}
int vfs_rmdir(const char*c,const char*p){return VFS_ENOTEMPTY;}
int vfs_rename(const char*c,const char*a,const char*b){return VFS_EXDEV;}
void linux_socket_close(int f){}
int linux_socket_write(int f,const void*p,int n){return n;}
int linux_socket_read(int f,void*p,int n){return 0;}
int linux_socket_fcntl(int f,int c,uint64_t a){return c==3?2:0;}
void linux_epoll_notify_ready(int f,uint32_t e){}
'''

INIT = r'''
static uint64_t ptr(const void*p){return (uint64_t)(uintptr_t)p;}
static linux_ctx_t* init(void){
 memset(g_ctx,0,sizeof(g_ctx));memset(g_pipes,0,sizeof(g_pipes));memset(g_exits,0,sizeof(g_exits));
 created=destroyed=fail_clone=fail_create=0;bad_pointer=readonly_pointer=0;
 allocated=mapped=fail_alloc_at=fail_map_at=alloc_calls=map_calls=0;
 wait_hook=0;
 g_syscall_kernel_rsp=ptr(frame+3);
 linux_ctx_t*c=ctx_reserve();c->pid=1;return c;
}
static void no_pipes(void){for(int i=0;i<LINUX_PIPE_MAX;i++)assert(!g_pipes[i].in_use);}
'''


class KernelLinuxLifecycleTests(unittest.TestCase):
    def check(self, body):
        run_c(ADAPTER + implementation() + INIT + '\nint main(void){' + body + 'return 0;}', [], stub_gfx=False)

    def test_pipe_failures_do_not_consume_descriptors_or_resources(self):
        self.check(r'''
 linux_ctx_t*c=init();int pair[2]={91,92};
 for(int available=0;available<=1;available++){
  for(int f=0;f<LINUX_FD_MAX;f++)c->fds[f]=LINUX_FD_TTY;
  if(available)c->fds[7]=LINUX_FD_NONE;
  for(int i=0;i<100;i++){
   assert((int64_t)call(22,ptr(pair),0,0,0,0,0)==-24);no_pipes();
   assert(pair[0]==91&&pair[1]==92);
   if(available)assert(c->fds[7]==LINUX_FD_NONE);
  }
 }
 c=init();bad_pointer=pair;
 for(int i=0;i<100;i++){assert((int64_t)call(22,ptr(pair),0,0,0,0,0)==-14);no_pipes();}
 assert(c->fds[3]==LINUX_FD_NONE);bad_pointer=0;
 for(int i=0;i<100;i++){
  assert(call(22,ptr(pair),0,0,0,0,0)==0);assert(pair[0]==3&&pair[1]==4);
  linux_fd_release(c,pair[0]);linux_fd_release(c,pair[1]);no_pipes();
 }
''')

    def test_pipe_direction_backpressure_eof_and_vectored_short_write(self):
        self.check(r'''
 linux_ctx_t*c=init();int pair[2];char data[4096];memset(data,'A',sizeof(data));
 assert(call(293,ptr(pair),0x800,0,0,0,0)==0);
 assert((int64_t)call(1,pair[0],ptr(data),1,0,0,0)==-9);
 assert((int64_t)call(0,pair[1],ptr(data),1,0,0,0)==-9);
 assert((int64_t)call(1,100,ptr(data),1,0,0,0)==-9);
 assert((int64_t)call(0,pair[0],ptr(data),1,0,0,0)==-11);
 assert(call(1,pair[1],ptr(data),4094,0,0,0)==4094);
 uint64_t iov[4]={ptr(data),4,ptr(data),4};
 assert(call(20,pair[1],ptr(iov),2,0,0,0)==2);
 assert((int64_t)call(20,pair[1],ptr(iov),2,0,0,0)==-11);
 assert(call(0,pair[0],ptr(data),4096,0,0,0)==4096);
 linux_fd_release(c,pair[1]);assert(call(0,pair[0],ptr(data),1,0,0,0)==0);
 linux_fd_release(c,pair[0]);no_pipes();
 assert(call(22,ptr(pair),0,0,0,0,0)==0);linux_fd_release(c,pair[0]);
 assert((int64_t)call(1,pair[1],ptr(data),1,0,0,0)==-32);
 linux_fd_release(c,pair[1]);no_pipes();
''')

    def test_clone_failure_is_atomic_and_tls_uses_linux_flag(self):
        self.check(r'''
 linux_ctx_t*c=init();c->brk=0x28123456;c->mmap_next=0x30123000;
 assert(call(56,0x100|0x80000,0,0,0,0x28008000,0)==2);assert(tls_seen==0x28008000);
 assert(call(56,0x100|8,0,0,0,0x28009000,0)==3);assert(tls_seen==0x28004000);
 assert(call(57,0,0,0,0,0,0)==4);
 assert(ctx_by_pid(4)->brk==c->brk&&ctx_by_pid(4)->mmap_next==c->mmap_next);
 for(int i=0;i<LINUX_MAX_PROCS;i++)g_ctx[i].in_use=1;
 int count=created;
 assert((int64_t)call(56,0x100,0,0,0,0,0)==-11);assert(created==count);
 assert((int64_t)call(57,0,0,0,0,0,0)==-11);assert(created==count);
 c=init();fail_create=1;
 for(int n=0;n<100;n++){
  assert((int64_t)call(56,0x100,0,0,0,0,0)==-11);
  assert((int64_t)call(57,0,0,0,0,0,0)==-11);
 }
 assert(destroyed==100);
 for(int i=1;i<LINUX_MAX_PROCS;i++)assert(!g_ctx[i].in_use);
 fail_create=0;fail_clone=1;assert((int64_t)call(57,0,0,0,0,0,0)==-12);
 for(int i=1;i<LINUX_MAX_PROCS;i++)assert(!g_ctx[i].in_use);
''')

    def test_wait_nohang_leaves_status_and_reaps_exit_once(self):
        self.check(r'''
 init();linux_ctx_t*child=ctx_reserve();child->pid=2;child->ppid=1;
 int status=123;
 assert(call(61,2,ptr(&status),1,0,0,0)==0&&status==123);
 assert(call(61,(uint64_t)-1,ptr(&status),1,0,0,0)==0&&status==123);
 assert((int64_t)call(61,99,ptr(&status),1,0,0,0)==-10);
 exit_record(2,1,7);child->in_use=0;
 assert(call(61,2,ptr(&status),1,0,0,0)==2&&status==(7<<8));
 assert((int64_t)call(61,2,ptr(&status),1,0,0,0)==-10);
 assert((int64_t)call(61,0,ptr(&status),1,0,0,0)==-95);
 assert((int64_t)call(61,2,ptr(&status),0x100,0,0,0)==-22);
''')

    def test_output_permissions_and_tls_fail_before_side_effects(self):
        self.check(r'''
 init();int pair[2]={41,42};readonly_pointer=pair;
 assert((int64_t)call(22,ptr(pair),0,0,0,0,0)==-14);no_pipes();
 assert(pair[0]==41&&pair[1]==42);
 assert((int64_t)call(0,0,ptr(pair),4,0,0,0)==-14);
 assert(call(1,1,ptr(pair),4,0,0,0)==4); // readable memory remains a valid input
 assert((int64_t)call(56,0x100|0x100000,0,ptr(pair),0,0,0)==-14&&created==0);
 assert((int64_t)call(56,0x100|0x80000,0,0,0,0x0000800000000000ULL,0)==-1&&created==0);
 assert((int64_t)call(158,0x1002,0x0000800000000000ULL,0,0,0,0)==-1);
 assert(call(158,0x1002,0x28008000,0,0,0,0)==0&&tls_seen==0x28008000);
 assert((int64_t)call(158,0x1003,0,0,0,0,0)==-14);
 readonly_pointer=0;
 assert(call(56,0x100|0x100000,0,ptr(pair),0,0,0)==2&&pair[0]==2);
''')

    def test_brk_and_mmap_allocation_failures_release_partial_pages(self):
        self.check(r'''
 for(int mapping=0;mapping<2;mapping++)for(int failure=1;failure<=3;failure++){
  linux_ctx_t*c=init();uint64_t before=c->brk;
  if(mapping)fail_map_at=failure;else fail_alloc_at=failure;
  assert(call(12,before+3*4096,0,0,0,0,0)==before);
  assert(c->brk==before&&allocated==0&&mapped==0);
  c=init();before=c->mmap_next;
  if(mapping)fail_map_at=failure;else fail_alloc_at=failure;
  assert((int64_t)call(9,0,3*4096,3,0x22,(uint64_t)-1,0)==-12);
  assert(c->mmap_next==before&&allocated==0&&mapped==0);
 }
 linux_ctx_t*c=init();uint64_t before=c->brk;
 assert(call(12,1,0,0,0,0,0)==before&&mapped==0); // cannot unmap code/kernel below heap
 assert(call(12,before+4097,0,0,0,0,0)==before+4097&&mapped==2);
 assert(call(12,before,0,0,0,0,0)==before&&mapped==0&&allocated==0);
 assert((int64_t)call(9,0,UINT64_MAX,3,0x22,(uint64_t)-1,0)==-12);
 assert(call(9,0,4097,3,0x22,(uint64_t)-1,0)==MMAP_BASE&&mapped==2);
 assert(c->mmap_next==MMAP_BASE+8192);
''')

    def test_writev_length_cap_never_skips_to_next_vector(self):
        self.check(r'''
 linux_ctx_t*c=init();c->fds[3]=10;char byte='x';
 uint64_t iov[]={ptr(&byte),LINUX_IO_MAX+1,ptr(&byte),1};
 assert(call(20,3,ptr(iov),2,0,0,0)==LINUX_IO_MAX);
 iov[0]=0;iov[1]=1;
 assert((int64_t)call(20,3,ptr(iov),2,0,0,0)==-14);
 iov[0]=ptr(&byte);iov[1]=1;iov[2]=0;iov[3]=1;
 assert(call(20,3,ptr(iov),2,0,0,0)==1);
''')

    def test_file_operation_errors_reach_linux_callers(self):
        self.check(r'''
 init();
 assert((int64_t)call(82,ptr("/one"),ptr("/home/two"),0,0,0,0)==VFS_EXDEV);
 assert((int64_t)call(84,ptr("/home"),0,0,0,0,0)==VFS_ENOTEMPTY);
''')

    def test_descriptor_flags_duplication_and_pipe_readiness(self):
        self.check(r'''
 linux_ctx_t*c=init();int pair[2];char byte='x';
 assert(call(293,ptr(pair),0x80800,0,0,0,0)==0);
 int r=pair[0],w=pair[1];
 assert(call(72,r,1,0,0,0,0)==1 && call(72,w,3,0,0,0,0)==0x801);
 assert(linux_fd_poll(c->fds[r],5)==0 && linux_fd_poll(c->fds[w],5)==4);
 assert(call(1,w,ptr(&byte),1,0,0,0)==1);
 assert(linux_fd_poll(c->fds[r],5)==1);
 int dup=(int)call(32,r,0,0,0,0,0);assert(dup!=r);
 assert(call(72,dup,1,0,0,0,0)==0 && call(72,dup,3,0,0,0,0)==0x800);
 assert(call(72,dup,4,0,0,0,0)==0 && call(72,r,3,0,0,0,0)==0);
 int high=(int)call(72,r,1030,40,0,0,0);assert(high==40 && c->fd_flags[40]==1);
 assert((int64_t)call(292,r,r,0,0,0,0)==-22);
 assert(call(33,r,50,0,0,0,0)==50 && c->fd_flags[50]==0);
 assert(call(0,dup,ptr(&byte),1,0,0,0)==1);
 linux_fd_release(c,w);assert(linux_fd_poll(c->fds[r],5)==16);
 assert(call(0,r,ptr(&byte),1,0,0,0)==0);
 assert((int64_t)call(72,63,3,0,0,0,0)==-9);
 assert((int64_t)call(293,ptr(pair),1,0,0,0,0)==-22);
 linux_ctx_free(1);no_pipes();
''')

    def test_blocking_pipe_resumes_after_producer_runs(self):
        code = ADAPTER + implementation() + INIT + r'''
static int writer,waits;
static void produce(void){waits++;char data='q';assert(call(1,writer,ptr(&data),1,0,0,0)==1);}
int main(void){
 linux_ctx_t*c=init();int pair[2];char data=0;
 assert(call(22,ptr(pair),0,0,0,0,0)==0);
 writer=pair[1];wait_hook=produce;
 assert(call(0,pair[0],ptr(&data),1,0,0,0)==1 && data=='q' && waits==1);
 linux_ctx_free(1);no_pipes();return 0;
}
'''
        run_c(code, [], stub_gfx=False)

    def test_terminal_ioctl_does_not_claim_job_control_support(self):
        self.check(r'''
 init();uint16_t size[4]={0};int group=1234;
 assert((int64_t)call(16,0,0x540f,ptr(&group),0,0,0)==-25 && group==1234);
 assert((int64_t)call(16,0,0x5401,ptr(size),0,0,0)==-25);
 assert(call(16,0,0x5413,ptr(size),0,0,0)==0 && size[0]==25 && size[1]==80);
 assert((int64_t)call(16,0,0x5413,0,0,0,0)==-14);
 assert((int64_t)call(16,63,0x5413,ptr(size),0,0,0)==-9);
''')


if __name__ == '__main__':
    unittest.main()
