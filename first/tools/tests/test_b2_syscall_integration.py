import unittest
from test_gui_framework import run_c


B2_STUBS = r'''
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include "linux.h"
#include "port.h"
void* kmalloc(size_t s) { return malloc(s); }
void  kfree(void* p) { free(p); }
static linux_ctx_t g_ctx;
static int g_ctx_ready = 0;
linux_ctx_t* linux_ctx_current(void) {
    if (g_ctx_ready) return &g_ctx;
    return 0;
}
int net_tcp_connect(const uint8_t d[4], uint16_t p, void** o, int t) {
    (void)d;(void)p;(void)t; if(o)*o=(void*)1; return 0;
}
int net_tcp_connect_start(const uint8_t d[4], uint16_t p, void** o) {
    (void)d;(void)p; if(o)*o=(void*)1; return 0;
}
int net_tcp_send(void* c, const void* data, int len) { (void)c;(void)data; return len; }
int net_tcp_recv(void* c, void* buf, int cap, int t) { (void)c;(void)buf;(void)cap;(void)t; return -1; }
void net_tcp_close(void* c) { (void)c; }
uint32_t net_tcp_generation(void* c) { (void)c; return 1; }
int net_tcp_valid(void* c) { (void)c; return 1; }
int net_tcp_poll(void* c) { (void)c; return 0; }
int net_tcp_error(void* c) { (void)c; return 0; }
int net_tcp_local_address(void* c, uint8_t out[4], uint16_t* port) {
    (void)c; if(out){out[0]=127;out[1]=0;out[2]=0;out[3]=1;} if(port)*port=0; return 0;
}
void net_poll(void) {}
int linux_fd_poll(int fd, int events) { (void)fd; return events; }
uint32_t get_ticks(void) { static uint32_t t; return ++t; }
port_class_t port_classify(int32_t p) {
    if (p == 0) return PORT_CLASS_RESERVED;
    if (p >= 1 && p <= PORT_CONTROL_MAX) return PORT_CLASS_CONTROL;
    if (p >= PORT_CONTROL_MAX + 1 && p <= 65535) return PORT_CLASS_NETWORK;
    return PORT_CLASS_INVALID;
}
int port_audit_push(port_event_t ev, int port, const port_principal_t* who) {
    (void)ev;(void)port;(void)who; return 0;
}
int port_net_bind_check(int proto, int family, const uint8_t addr[4], int port,
                        const port_principal_t* caller, uint32_t flags, int* out_grant) {
    (void)proto;(void)family;(void)addr;(void)port;(void)caller;(void)flags;
    if (out_grant) *out_grant = 0;
    return 0;
}
int port_net_bind_commit(int proto, int family, const uint8_t addr[4], int port,
                         const port_principal_t* caller, uint32_t flags, int grant) {
    (void)proto;(void)family;(void)addr;(void)port;(void)caller;(void)flags;(void)grant;
    return 0;
}
int port_net_listen(int proto, int pid, int port, int backlog) {
    (void)proto;(void)pid;(void)port;(void)backlog; return 0;
}
int uaccess_ok(const void* p, unsigned long n) { (void)p; return n <= 65536; }
int uaccess_write_ok(const void* p, unsigned long n) { (void)p; return n <= 65536; }
void syslog(int level, const char* fmt, ...) { (void)level; (void)fmt; }
void sched_sleep(uint32_t ms) { (void)ms; }   /* T5.1 */
static void ctx_init(void) {
    g_ctx.pid = 1; g_ctx.in_use = 1;
    for (int i = 0; i < LINUX_FD_MAX; i++) g_ctx.fds[i] = LINUX_FD_NONE;
    g_ctx_ready = 1;
}
'''


B2_LD_IO_STUBS = r'''
#include "linux_elf_loader.h"
/* This fixture supplies already-loaded images. File I/O belongs to the
 * dependency-loader tests and must never be used by relocation/TLS here. */
int linux_blob_exists(const char* path) {
    (void)path; assert(!"unexpected dependency lookup"); return 0;
}
int linux_blob_open(const char* path, linux_blob_t* out) {
    (void)path; (void)out; assert(!"unexpected blob open"); return -2;
}
void linux_blob_close(linux_blob_t* b) {
    (void)b; assert(!"unexpected blob close");
}
uint64_t linux_blob_size(const linux_blob_t* b) {
    (void)b; assert(!"unexpected blob size query"); return 0;
}
int linux_elf_parse(linux_blob_t* b, linux_elf_info_t* out) {
    (void)b; (void)out; assert(!"unexpected ELF parse"); return -1;
}
int linux_elf_map_segments(linux_blob_t* b, const linux_elf_info_t* info,
                           uint64_t base, uint64_t* out_entry) {
    (void)b; (void)info; (void)base; (void)out_entry;
    assert(!"unexpected ELF map"); return -1;
}
'''


class TestB2SyscallIntegration(unittest.TestCase):
    def test_chrome_startup_syscall_sequence(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include "linux_socket.h"
#include "linux_epoll.h"
#include "linux_ipc.h"
#include "linux.h"
''' + B2_STUBS + r'''
#include "linux_epoll.c"
#include "linux_ipc.c"
#include "linux_unix.c"
#include "linux_socket.c"
int main(void){
    ctx_init();
    linux_ipc_reset();
    linux_epoll_reset();

    uint64_t r;

    r = linux_socket_begin(291, 0, 0, 0, 0, 0, 0);
    assert((int)r >= 0);
    int epfd = (int)r;

    r = linux_socket_begin(41, 2, 1, 0, 0, 0, 0);
    assert((int)r >= 0);
    int sock_fd = (int)r;

    epoll_event_t ev = {0x001u, (uint64_t)sock_fd};
    r = linux_socket_begin(233, (uint64_t)epfd, 1u, (uint64_t)sock_fd,
                           (uint64_t)(uintptr_t)&ev, 0, 0);
    assert(r == 0);

    int shmid = linux_ipc_shmget(IPC_PRIVATE, 65536, IPC_CREAT);
    assert(shmid >= 0);
    void* shm = linux_ipc_shmat(shmid, 0, 0);
    assert((uintptr_t)shm != (uintptr_t)-9 && (uintptr_t)shm != (uintptr_t)-13);

    int pass_fd = sock_fd;
    int raw_sp[2];
    assert(linux_unix_socketpair(raw_sp) == 0);
    int sent = linux_unix_sendmsg(raw_sp[0], "IPC", 3, &pass_fd, 1, 0);
    assert(sent == 3);
    char buf[16];
    int out_fds[16];
    int out_fd_count = 0;
    int recvd = linux_unix_recvmsg(raw_sp[1], buf, 16, out_fds, &out_fd_count, 0);
    assert(recvd == 3);
    assert(out_fd_count == 1);
    assert(out_fds[0] == sock_fd);

    epoll_event_t out_ev[4];
    r = linux_socket_begin(232, (uint64_t)epfd, (uint64_t)(uintptr_t)out_ev, 4, 0, 0, 0);
    assert((int64_t)r >= 0);

    assert(linux_ipc_shmctl(shmid, IPC_RMID, 0) == 0);

    return 0;
}
''', [], stub_gfx=True)

    def test_no_enosys_for_handled_syscalls(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include "linux_socket.h"
#include "linux_ipc.h"
#include "linux.h"
''' + B2_STUBS + r'''
#include "linux_epoll.c"
#include "linux_ipc.c"
#include "linux_unix.c"
#include "linux_socket.c"
int main(void){
    ctx_init();
    linux_ipc_reset();
    linux_epoll_reset();

    uint64_t nums[] = {
        291, 232, 233, 281,
        29, 30, 31, 67,
        51, 52, 54, 55, 288,
        7, 271,
    };
    int n = sizeof(nums) / sizeof(nums[0]);
    for (int i = 0; i < n; i++) {
        uint64_t num = nums[i];
        int handled = linux_socket_handled(num) || linux_ipc_handled(num);
        assert(handled == 1);
    }
    uint64_t linux_c_nums[] = {
        168, 293, 25, 26, 28, 98, 99, 129, 203, 204, 302, 316, 283, 294,
    };
    int nc = sizeof(linux_c_nums) / sizeof(linux_c_nums[0]);
    for (int i = 0; i < nc; i++) {
        assert(linux_socket_handled(linux_c_nums[i]) == 0);
        assert(linux_ipc_handled(linux_c_nums[i]) == 0);
    }
    return 0;
}
''', [], stub_gfx=True)

    def test_relocation_and_tls_integration(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include "linux_ld.h"
#include "linux_ipc.h"
#include "linux.h"
''' + B2_STUBS + B2_LD_IO_STUBS + r'''
#include "linux_ld.c"
#include "linux_ipc.c"
int main(void){
    linux_ld_reset();
    linux_ipc_reset();

    int idx = linux_ld_add_dep("libc.so.6", 0x400000, 0x200000);
    assert(idx >= 0);
    linux_ld_get_ctx()->deps[idx].tls_size = 128;

    idx = linux_ld_add_dep("libchrome.so", 0x600000, 0x500000);
    assert(idx >= 0);
    linux_ld_get_ctx()->deps[idx].tls_size = 256;

    uint64_t image[8];
    memset(image, 0, sizeof(image));
    uint64_t symtab[2] = {0, 0x400800};
    linux_ld_rela_t rela[3];
    rela[0].r_offset = 0;  rela[0].r_type = R_X86_64_RELATIVE;  rela[0].r_sym = 0; rela[0].r_addend = 0x800;
    rela[1].r_offset = 8;  rela[1].r_type = R_X86_64_JUMP_SLOT; rela[1].r_sym = 1; rela[1].r_addend = 0;
    rela[2].r_offset = 16; rela[2].r_type = R_X86_64_64;         rela[2].r_sym = 1; rela[2].r_addend = 0x100;
    assert(linux_ld_relocate(0x400000, image, rela, 3, symtab, 2) == 0);
    assert(image[0] == 0x400800);
    assert(image[1] == 0x400800);
    assert(image[2] == 0x400900);

    uint64_t tls_base, tls_size;
    assert(linux_ld_load_tls_image(&tls_base, &tls_size) == 0);
    assert(tls_size == 384);

    int shmid = linux_ipc_shmget(IPC_PRIVATE, (int)tls_size, IPC_CREAT);
    assert(shmid >= 0);
    void* shm = linux_ipc_shmat(shmid, 0, 0);
    assert((uintptr_t)shm != (uintptr_t)-9);
    linux_ipc_shmctl(shmid, IPC_RMID, 0);

    return 0;
}
''', [], stub_gfx=True)


if __name__ == "__main__":
    unittest.main()
