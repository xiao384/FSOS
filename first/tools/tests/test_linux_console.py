import unittest
from test_gui_framework import run_c

ADAPTER=r'''
#include <assert.h>
#include <string.h>
#define FSOS_CPU_H
static unsigned long long irq_save(void){return 0;}
static void irq_restore(unsigned long long x){(void)x;}
#include "linux.h"
static int next_pid=100,alive[512],calls,pid_owner[512],argc_seen;
static int tty_focus=-1,focus_calls,close_calls,last_closed=-1,terminate_calls;
static char arguments[9][201],cwd_seen[256];
int sched_is_dead(int p){return p>=100 ? !alive[p] : 0;}
int linux_exec_big(const char*const* a,int n){calls++;argc_seen=n;for(int i=0;i<n;i++)strcpy(arguments[i],a[i]);assert(!a[n]);arguments[n][0]=0;alive[next_pid]=1;return next_pid++;}
int linux_set_tty_owner(int p,int o){pid_owner[p]=o;return 0;}
int linux_set_cwd_of(int p,const char*s){(void)p;strcpy(cwd_seen,s);return 0;}
void linux_terminate_tty(int owner){terminate_calls++;for(int i=100;i<512;i++)if(pid_owner[i]==owner)alive[i]=0;}
int port_tty_set_focus(int s){focus_calls++;tty_focus=s;return 0;}
int port_tty_session_closed(int s){close_calls++;last_closed=s;if(tty_focus==s)tty_focus=-1;return 0;}
/* P2: "ssh -V" 走通用 execve 链 (linux.c); 控制台测试桩只验证路由分支。 */
int linux_execve_argv(const char* path,const char*const* argv,int argc,const char*const* envp,int envc){
    (void)path;(void)argv;(void)envp;calls++;argc_seen=argc;if(envc)argc_seen+=envc;return next_pid++;
}
#include "linux_console.c"
'''
class LinuxConsoleTests(unittest.TestCase):
 def test_routing_quotes_cwd_and_session_isolation(self):
  run_c(ADAPTER+r'''
int main(void){
 int p=linux_console_command(2,"echo one");assert(p==100);
 assert(!strcmp(arguments[1],"ash")&&!strcmp(arguments[3],"echo one"));
 assert(linux_console_command(2,"pwd")==-16);
 assert(linux_console_write(2,"one",3)==3);
 assert(linux_console_command(3,"pwd")==101);
 char buf[32]={0};assert(linux_console_poll(3,buf,32)==0);
 assert(linux_console_poll(2,buf,32)==3&&!memcmp(buf,"one",3));
 linux_console_exit(2,p,"/home",0);alive[p]=0;
 assert(linux_console_command(2,"ls -l 'file name'")==102);
 assert(!strcmp(arguments[0],"ls")&&!strcmp(arguments[2],"file name"));
 assert(!strcmp(cwd_seen,"/home"));alive[102]=0;
 assert(linux_console_command(2,"cat x | wc")==103);
 assert(!strcmp(arguments[1],"ash")&&!strcmp(arguments[3],"cat x | wc"));alive[103]=0;
 assert(linux_console_command(2,"ls 'unterminated")==-22);
 assert(linux_console_command(2,"ssh host")==-95);
 assert(linux_console_command(2,"code")==-95);
 assert(linux_console_command(2,"ls 1 2 3 4 5 6 7 8")==-7);
 return 0;
}
''',[])
 def test_output_bounds_and_explicit_overflow(self):
  run_c(ADAPTER+r'''
int main(void){
 assert(linux_console_command(2,"pwd")>0);
 static char data[OUTPUT_BYTES+5],buf[4096];memset(data,'x',sizeof data);
 assert(linux_console_write(2,data,sizeof data)==OUTPUT_BYTES);
 assert(linux_console_poll(2,buf,4097)==-22);
 for(int i=0;i<4;i++)assert(linux_console_poll(2,buf,sizeof buf)==4096);
 int n=linux_console_poll(2,buf,sizeof buf);assert(n>0);buf[n]=0;assert(strstr(buf,"buffer full"));
 linux_console_close(2);assert(linux_console_poll(2,buf,sizeof buf)==0);
 return 0;
}
''',[])
 def test_persistent_shell_argv_and_isolated_nonblocking_input(self):
  run_c(ADAPTER+r'''
int main(void){
 int p=linux_console_command(2,"sh");assert(p==100 && argc_seen==2);
 assert(!strcmp(arguments[0],"busybox") && !strcmp(arguments[1],"ash"));
 assert(!arguments[2][0] && tty_focus==2 && pid_owner[p]==2);
 assert(linux_console_command(3,"cat")==101);
 char buf[32]={0};
 assert(linux_console_read_input(2,buf,sizeof(buf))==-11);
 assert(linux_console_input(2,"one\n",4)==4);
 assert(linux_console_read_input(3,buf,sizeof(buf))==-11);
 assert(linux_console_read_input(2,buf,2)==2 && !memcmp(buf,"on",2));
 assert(linux_console_read_input(2,buf,sizeof(buf))==2 && !memcmp(buf,"e\n",2));
 assert(linux_console_read_input(2,buf,sizeof(buf))==-11);
 assert(linux_console_input(99,"x",1)==-9);
 assert(linux_console_read_input(99,buf,sizeof(buf))==-9);
 assert(linux_console_input(2,0,1)==-22);
 assert(linux_console_input(2,"",-1)==-22);
 assert(linux_console_read_input(2,0,1)==-22);
 assert(linux_console_read_input(2,buf,-1)==-22);
 assert(linux_console_read_input(2,0,0)==0);
 return 0;
}
''',[])
 def test_input_full_queue_is_atomic_and_wrap_preserves_order(self):
  run_c(ADAPTER+r'''
int main(void){
 assert(linux_console_command(2,"sh")>0);
 static char data[INPUT_BYTES],out[INPUT_BYTES];
 for(int i=0;i<INPUT_BYTES;i++)data[i]=(char)('a'+i%26);
 assert(linux_console_input(2,data,sizeof(data)+1)==-22);
 assert(linux_console_input(2,data,sizeof(data))==sizeof(data));
 assert(linux_console_input(2,"lost",4)==-11);
 assert(linux_console_read_input(2,out,3500)==3500);
 assert(!memcmp(out,data,3500));
 /* The next write crosses the circular buffer end after the unread tail. */
 assert(linux_console_input(2,data,3500)==3500);
 assert(linux_console_input(2,"x",1)==-11);
 assert(linux_console_read_input(2,out,sizeof(out))==sizeof(out));
 assert(!memcmp(out,data+3500,INPUT_BYTES-3500));
 assert(!memcmp(out+(INPUT_BYTES-3500),data,3500));
 assert(linux_console_read_input(2,out,sizeof(out))==-11);
 assert(linux_console_input(2,"ok\n",3)==3);
 assert(linux_console_read_input(2,out,sizeof(out))==3 && !memcmp(out,"ok\n",3));
 return 0;
}
''',[])
 def test_eof_drains_queued_bytes_then_reopen_resets_input(self):
  run_c(ADAPTER+r'''
int main(void){
 int p=linux_console_command(2,"cat");assert(p>0);
 assert(linux_console_input(2,"last\n",5)==5);
 assert(linux_console_eof(2)==0 && linux_console_eof(2)==0);
 assert(linux_console_input(2,"extra",5)==-32);
 char buf[16]={0};
 assert(linux_console_read_input(2,buf,3)==3 && !memcmp(buf,"las",3));
 assert(linux_console_read_input(2,buf,16)==2 && !memcmp(buf,"t\n",2));
 assert(linux_console_read_input(2,buf,16)==0);
 linux_console_exit(2,p,"/home",0);alive[p]=0;
 assert(linux_console_command(2,"sh")>0);
 assert(linux_console_read_input(2,buf,16)==-11);
 assert(linux_console_input(2,"new\n",4)==4);
 assert(linux_console_read_input(2,buf,16)==4 && !memcmp(buf,"new\n",4));
 assert(!strcmp(cwd_seen,"/home"));
 linux_console_close(2);assert(linux_console_eof(2)==-9);
 return 0;
}
''',[])
 def test_cancel_terminates_session_and_reopen_drops_stale_input(self):
  run_c(ADAPTER+r'''
int main(void){
 int p=linux_console_command(2,"sh");assert(p>0);
 assert(linux_console_input(2,"stale\n",6)==6);
 linux_console_cancel(2);
 assert(!linux_console_status(2) && !alive[p] && terminate_calls==1);
 assert(linux_console_input(2,"x",1)==-9);
 assert(tty_focus==-1 && last_closed==2);
 assert(linux_console_command(2,"sh")>0 && tty_focus==2);
 char buf[16];assert(linux_console_read_input(2,buf,16)==-11);
 linux_console_close(2);assert(!linux_console_status(2) && tty_focus==-1);
 assert(linux_console_read_input(2,buf,16)==-9);
 return 0;
}
''',[])
 def test_child_exit_does_not_close_main_shell_focus_or_change_cwd(self):
  run_c(ADAPTER+r'''
int main(void){
 int p=linux_console_command(2,"sh");assert(p>0 && tty_focus==2);
 linux_console_exit(2,p+50,"/tmp",9);
 assert(close_calls==0 && tty_focus==2 && linux_console_status(2));
 assert(!strcmp(find(2)->cwd,"/") && find(2)->exit_status==0);
 linux_console_exit(2,p,"/home",7);
 assert(close_calls==1 && last_closed==2 && tty_focus==-1);
 assert(!strcmp(find(2)->cwd,"/home") && find(2)->exit_status==7);
 alive[p]=0;assert(!linux_console_status(2));
 assert(linux_console_command(2,"pwd")>0 && !strcmp(cwd_seen,"/home"));
 return 0;
}
''',[])
 def test_poll_reports_input_eof_and_output_capacity(self):
  run_c(ADAPTER+r'''
int main(void){
 assert(linux_console_poll_events(99,5)==32);
 assert(linux_console_command(2,"sh")>0);
 assert(linux_console_poll_events(2,5)==4);
 assert(linux_console_poll_events(2,1)==0);
 assert(linux_console_input(2,"a",1)==1);
 assert(linux_console_poll_events(2,5)==5);
 char byte;assert(linux_console_read_input(2,&byte,1)==1);
 assert(linux_console_poll_events(2,5)==4);
 assert(linux_console_eof(2)==0);
 assert(linux_console_poll_events(2,5)==5);
 static char full[OUTPUT_BYTES];
 assert(linux_console_write(2,full,sizeof(full))==sizeof(full));
 assert(linux_console_poll_events(2,5)==1);
 assert(linux_console_poll(2,&byte,1)==1);
 assert(linux_console_poll_events(2,5)==5);
 assert(linux_console_poll_events(2,0)==0);
 return 0;
}
''',[])

class StaticPieDependencyTests(unittest.TestCase):
 def test_dynamic_metadata_does_not_imply_external_libraries(self):
  run_c(r'''
#include <assert.h>
#include <string.h>
#include "linux_elf_loader.h"
static uint64_t dynamic[6]={36,8,35,8,0,0};
int linux_blob_read(const linux_blob_t*b,uint64_t off,void*out,int n){(void)b;if(off+n>sizeof dynamic)return -5;memcpy(out,(char*)dynamic+off,n);return n;}
#include "linux_elf_loader.c"
void* kmalloc(size_t n){(void)n;assert(0);return 0;}
void kfree(void*p){(void)p;assert(0);}
uint64_t pmm_alloc_frame(void){assert(0);return 0;}
void pmm_free_frame(uint64_t p){(void)p;assert(0);}
int paging_map_4k(uint64_t v,uint64_t p,uint64_t f){(void)v;(void)p;(void)f;assert(0);return -1;}
int64_t paging_query(uint64_t v,uint64_t* f){(void)v;(void)f;assert(0);return -1;}
int main(void){
 linux_blob_t b={0};linux_elf_info_t info={0};info.dyn_size=sizeof dynamic;
 assert(linux_elf_needs_libraries(&b,&info)==0);
 dynamic[2]=1;assert(linux_elf_needs_libraries(&b,&info)==1);
 dynamic[2]=35;info.dyn_size=16;assert(linux_elf_needs_libraries(&b,&info)==-8);
 return 0;
}
''',[])

if __name__=='__main__': unittest.main()

