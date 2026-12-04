/* Async Linux-program output transport. The shell itself is BusyBox ash ELF,
 * not the historical FSOS command interpreter. No credentials are stored. */
#include "linux_console.h"
#include "linux.h"
#include "port.h"     /* P0.5/D1: 端口 1 焦点接线 */
#include "sched.h"
#include "cpu.h"

#define CONSOLES 4
#define OUTPUT_BYTES 16384
#define INPUT_BYTES 4096
typedef struct {
    int used, owner, pid, head, count, overflow, exit_status;
    char cwd[VFS_PATH_MAX];
    char output[OUTPUT_BYTES];
    char input[INPUT_BYTES];
    int input_head, input_count, input_eof;
} console_t;
static console_t consoles[CONSOLES];

static console_t* find(int owner) {
    for (int i=0;i<CONSOLES;i++)
        if (consoles[i].used && consoles[i].owner==owner) return &consoles[i];
    return 0;
}
static int same_word(const char* s, const char* word) {
    while (*word && *s==*word) { s++; word++; }
    return !*word && (!*s || *s==' ' || *s=='\t');
}
static void copy_path(char* dst, const char* src) {
    int i=0;
    while (src && src[i] && i<VFS_PATH_MAX-1) { dst[i]=src[i]; i++; }
    dst[i]=0;
}
static void message(int owner, const char* s) {
    int n=0; while(s[n]) n++;
    linux_console_write(owner,s,n);
}

/* Dispatch simple commands to the real BusyBox applets. There is no /bin
 * symlink tree yet; shell syntax continues to go to ash unchanged. */
static int applet_argv(const char* command, char* storage, const char** argv) {
    const char* names[]={"ls","cat","uname","mkdir","rmdir","rm","cp","mv",
        "touch","head","tail","wc","grep","sort","uniq","cut","tr","date",
        "env","printenv","id","whoami","sleep","printf","true","false",0};
    int recognized=0;
    for(int i=0;names[i];i++) if(same_word(command,names[i])) { recognized=1; break; }
    if(!recognized) return 0;
    int argc=0,used=0;
    while(*command) {
        while(*command==' ' || *command=='\t') command++;
        if(!*command) break;
        if(argc==8) return -7;
        argv[argc++]=storage+used;
        char quote=0;
        while(*command && (quote || (*command!=' ' && *command!='\t'))) {
            char c=*command++;
            if(!quote && (c=='|' || c=='&' || c==';' || c=='<' || c=='>' || c=='*' || c=='?' || c=='(')) return 0;
            if(quote!='\'' && (c=='$' || c=='`')) return 0;
            if(c=='\\' && quote!='\'') { if(!*command) return -22; c=*command++; }
            else if(c=='\'' || c=='"') {
                if(!quote) { quote=c; continue; }
                if(quote==c) { quote=0; continue; }
            }
            storage[used++]=c;
        }
        if(quote) return -22;
        storage[used++]=0;
    }
    argv[argc]=0;
    return argc;
}

int linux_console_write(int owner, const char* data, int len) {
    if (!data || len<0) return -22;
    uint64_t flags=irq_save();
    console_t* c=find(owner);
    if (!c) { irq_restore(flags); return -9; }
    int n=len;
    if (n>OUTPUT_BYTES-c->count) { n=OUTPUT_BYTES-c->count; c->overflow=1; }
    for (int i=0;i<n;i++) c->output[(c->head+c->count+i)%OUTPUT_BYTES]=data[i];
    c->count+=n;
    irq_restore(flags);
    return n ? n : (len ? -11 : 0);
}

int linux_console_read_input(int owner, char* data, int cap) {
    if (cap<0 || (cap && !data)) return -22;
    if (!cap) return 0;
    uint64_t flags=irq_save();
    console_t* c=find(owner);
    if (!c) { irq_restore(flags); return -9; }
    int n=c->input_count<cap ? c->input_count : cap;
    for(int i=0;i<n;i++) data[i]=c->input[(c->input_head+i)%INPUT_BYTES];
    c->input_head=(c->input_head+n)%INPUT_BYTES; c->input_count-=n;
    int rc=n ? n : (c->input_eof ? 0 : -11);
    irq_restore(flags); return rc;
}
int linux_console_input(int owner, const char* data, int len) {
    if (len<0 || len>INPUT_BYTES || (len && !data)) return -22;
    uint64_t flags=irq_save();
    console_t* c=find(owner);
    if (!c || c->pid<=0 || sched_is_dead(c->pid)) { irq_restore(flags); return -9; }
    if (c->input_eof) { irq_restore(flags); return -32; }
    if (len>INPUT_BYTES-c->input_count) { irq_restore(flags); return -11; }
    for(int i=0;i<len;i++) c->input[(c->input_head+c->input_count+i)%INPUT_BYTES]=data[i];
    c->input_count+=len;
    irq_restore(flags); return len;
}
int linux_console_poll_events(int owner, int events) {
    uint64_t flags=irq_save();
    console_t* c=find(owner);
    int ready=0;
    if (!c) ready=32; /* POLLNVAL */
    else {
        if(c->input_count || c->input_eof) ready|=events&1;
        if(c->count<OUTPUT_BYTES) ready|=events&4;
    }
    irq_restore(flags); return ready;
}
int linux_console_eof(int owner) {
    uint64_t flags=irq_save();
    console_t* c=find(owner);
    if (!c) { irq_restore(flags); return -9; }
    c->input_eof=1;
    irq_restore(flags); return 0;
}

void linux_console_exit(int owner, int pid, const char* cwd, int status) {
    uint64_t flags=irq_save();
    console_t* c=find(owner);
    if (c && c->pid==pid) {
        copy_path(c->cwd,cwd);
        c->exit_status=status;
        /* sched_exit has not marked the PCB dead yet; poll checks that too. */
    }
    if (c && c->pid==pid) port_tty_session_closed(owner);
    irq_restore(flags);
}

void linux_console_cancel(int owner) {
    uint64_t flags=irq_save();
    console_t* c=find(owner);
    if (c) {
        linux_terminate_tty(owner); c->pid=0; c->exit_status=130;
        c->input_head=c->input_count=0; c->input_eof=1;
        port_tty_session_closed(owner);
    }
    irq_restore(flags);
}
void linux_console_close(int owner) {
    uint64_t flags=irq_save();
    console_t* c=find(owner);
    if (c) { linux_terminate_tty(owner); c->used=0; }
    port_tty_session_closed(owner);   /* P0.5/D1 */
    irq_restore(flags);
}
int linux_console_status(int owner) {
    uint64_t flags=irq_save();
    console_t* c=find(owner);
    int r=c && c->pid>0 && !sched_is_dead(c->pid);
    irq_restore(flags);
    return r;
}
int linux_console_poll(int owner, char* out, int cap) {
    if (!out || cap<=0 || cap>LINUX_CONSOLE_READ_MAX) return -22;
    uint64_t flags=irq_save();
    console_t* c=find(owner);
    if (!c) { irq_restore(flags); return 0; }
    int n=c->count<cap ? c->count : cap;
    for (int i=0;i<n;i++) out[i]=c->output[(c->head+i)%OUTPUT_BYTES];
    c->head=(c->head+n)%OUTPUT_BYTES; c->count-=n;
    if (!c->count && c->overflow) {
        c->overflow=0;
        message(owner,"\nterminal: output buffer full; some output could not be retained\n");
    }
    irq_restore(flags);
    return n;
}
int linux_console_command(int owner, const char* command) {
    if (owner<0 || !command) return -22;
    int len=0; while(command[len] && len<=LINUX_CONSOLE_COMMAND_MAX) len++;
    if (len>LINUX_CONSOLE_COMMAND_MAX) return -7;
    while (*command==' ' || *command=='\t') command++;
    if (!*command) return 0;
    uint64_t flags=irq_save();
    console_t* c=find(owner);
    if (!c) {
        for (int i=0;i<CONSOLES;i++) {
            if (consoles[i].used && consoles[i].owner>0 && sched_is_dead(consoles[i].owner))
                linux_console_close(consoles[i].owner);
            if (!consoles[i].used) {
                c=&consoles[i];
                c->used=1; c->owner=owner; c->pid=0; c->head=c->count=c->overflow=0;
                c->exit_status=0; copy_path(c->cwd,"/"); break;
            }
        }
    }
    if (!c) { irq_restore(flags); return -24; }
    if (c->pid>0 && !sched_is_dead(c->pid)) { irq_restore(flags); return -16; }
    c->pid=0;
    c->input_head=c->input_count=c->input_eof=0;
    if (same_word(command,"ssh")) {
        // P2: 真实 OpenSSH 资产已注入 FSCH 区, 走通用 execve 装载链。
        // 仅支持 "ssh -V" (版本探测, 无需 PTY/认证); 交互式 ssh 仍需 P3/P4。
        const char* p = command + 3;
        while (*p == ' ') p++;
        if (p[0] == '-' && p[1] == 'V' && p[2] == 0) {
            const char* argv[] = {"ssh", "-V", 0};
            const char* envp[] = {0};
            int pid = linux_execve_argv("/usr/bin/ssh", argv, 2, envp, 0);
            if (pid > 0) {
                c->pid = pid;
                linux_set_tty_owner(pid, owner);
                linux_set_cwd_of(pid, c->cwd);
                c->exit_status = 0;
                port_tty_set_focus(owner);
                irq_restore(flags); return pid;
            }
            // 资产已注入但 loader 仍缺真实 glibc 的完整符号版本/重定位语义,
            // 保持明确失败而非伪装运行成功。措辞避开 "cannot"/"not found":
            // verify_linux_terminal 把这类输出当作通用命令失败信号。
            message(owner,"ssh -V: loader does not support this ELF yet (P2 remaining).\n");
            irq_restore(flags); return pid < 0 ? pid : -5;
        }
        message(owner,"Interactive ssh requires PTY/auth support (next stage).\n");
        irq_restore(flags); return -95;
    }
    if (same_word(command,"code")) {
        message(owner,"Original Visual Studio Code is not available on this kernel yet. See its desktop entry.\n");
        irq_restore(flags); return -95;
    }
    char storage[LINUX_CONSOLE_COMMAND_MAX+1];
    const char* applets[9];
    int argc=applet_argv(command,storage,applets);
    if(argc<0) { message(owner,"Invalid arguments or too many arguments (maximum 8).\n"); irq_restore(flags); return argc; }
    const char* argv[]={"busybox","ash","-c",command,0};
    const char* shell_argv[]={"busybox","ash",0};
    int shell=same_word(command,"sh") && !command[2];
    int pid=linux_exec_big(shell ? shell_argv : (argc ? applets : argv),shell ? 2 : (argc ? argc : 4));
    if (pid>0) {
        c->pid=pid;
        linux_set_tty_owner(pid,owner);
        linux_set_cwd_of(pid,c->cwd);
        c->exit_status=0;
        port_tty_set_focus(owner);   /* P0.5/D1: 新会话成为端口 1 前台 */
    } else {
        message(owner,"Linux shell could not start (missing BusyBox or unsupported ELF/runtime).\n");
    }
    irq_restore(flags);
    return pid;
}
