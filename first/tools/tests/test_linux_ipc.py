import unittest
from test_gui_framework import run_c


IPC_STUBS = r'''
#include <stdarg.h>
#include <stdlib.h>
#include "linux.h"
void* kmalloc(size_t s) { return malloc(s); }
void  kfree(void* p) { free(p); }
linux_ctx_t* linux_ctx_current(void) { return 0; }
void syslog(int level, const char* fmt, ...) { (void)level; (void)fmt; }
'''


class TestLinuxIpc(unittest.TestCase):
    def test_shmget_and_shmat(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "linux_ipc.h"
''' + IPC_STUBS + r'''
#include "linux_ipc.c"
int main(void){
    linux_ipc_reset();
    int shmid = linux_ipc_shmget(IPC_PRIVATE, 4096, IPC_CREAT);
    assert(shmid >= 0);
    char* p1 = (char*)linux_ipc_shmat(shmid, 0, 0);
    assert((uintptr_t)p1 != (uintptr_t)-9 && (uintptr_t)p1 != (uintptr_t)-13);
    strcpy(p1, "hello shm");
    char* p2 = (char*)linux_ipc_shmat(shmid, 0, 0);
    assert(strcmp(p2, "hello shm") == 0);
    assert(linux_ipc_shmdt(p1) == 0);
    assert(linux_ipc_shmdt(p2) == 0);
    assert(linux_ipc_shmctl(shmid, IPC_RMID, 0) == 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_shmget_key_match(self):
        run_c(r'''
#include <assert.h>
#include "linux_ipc.h"
''' + IPC_STUBS + r'''
#include "linux_ipc.c"
int main(void){
    linux_ipc_reset();
    int id1 = linux_ipc_shmget(0x12345, 1024, IPC_CREAT);
    assert(id1 >= 0);
    int id2 = linux_ipc_shmget(0x12345, 1024, 0);
    assert(id2 == id1);
    int id3 = linux_ipc_shmget(0x12345, 1024, IPC_CREAT | IPC_EXCL);
    assert(id3 == -17);
    linux_ipc_shmctl(id1, IPC_RMID, 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_shmctl_stat(self):
        run_c(r'''
#include <assert.h>
#include "linux_ipc.h"
''' + IPC_STUBS + r'''
#include "linux_ipc.c"
int main(void){
    linux_ipc_reset();
    int shmid = linux_ipc_shmget(IPC_PRIVATE, 8192, IPC_CREAT);
    assert(shmid >= 0);
    linux_ipc_shmat(shmid, 0, 0);
    int stat[3];
    assert(linux_ipc_shmctl(shmid, IPC_STAT, stat) == 0);
    assert(stat[1] == 8192);
    assert(stat[2] == 1);
    linux_ipc_shmctl(shmid, IPC_RMID, 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_shmctl_rmid(self):
        run_c(r'''
#include <assert.h>
#include "linux_ipc.h"
''' + IPC_STUBS + r'''
#include "linux_ipc.c"
int main(void){
    linux_ipc_reset();
    int shmid = linux_ipc_shmget(IPC_PRIVATE, 4096, IPC_CREAT);
    assert(shmid >= 0);
    assert(linux_ipc_shmctl(shmid, IPC_RMID, 0) == 0);
    void* p = linux_ipc_shmat(shmid, 0, 0);
    assert((uintptr_t)p == (uintptr_t)-9);
    return 0;
}
''', [], stub_gfx=True)

    def test_error_cases(self):
        run_c(r'''
#include <assert.h>
#include "linux_ipc.h"
''' + IPC_STUBS + r'''
#include "linux_ipc.c"
int main(void){
    linux_ipc_reset();
    assert(linux_ipc_shmget(IPC_PRIVATE, 0, 0) == -22);
    assert(linux_ipc_shmget(IPC_PRIVATE, -1, 0) == -22);
    assert(linux_ipc_shmat(99, 0, 0) == (void*)(uintptr_t)-9);
    assert(linux_ipc_shmctl(99, IPC_RMID, 0) == -9);
    assert(linux_ipc_shmdt((void*)0x1234) == -22);
    return 0;
}
''', [], stub_gfx=True)

    def test_max_segments(self):
        run_c(r'''
#include <assert.h>
#include "linux_ipc.h"
''' + IPC_STUBS + r'''
#include "linux_ipc.c"
int main(void){
    linux_ipc_reset();
    int count = 0;
    for (int i = 0; i < LINUX_SHM_MAX_SEGMENTS + 1; i++) {
        int id = linux_ipc_shmget(IPC_PRIVATE, 64, IPC_CREAT);
        if (id >= 0) count++;
        else assert(id == -28);
    }
    assert(count == LINUX_SHM_MAX_SEGMENTS);
    return 0;
}
''', [], stub_gfx=True)

    def test_handled_syscalls(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include "linux_ipc.h"
''' + IPC_STUBS + r'''
#include "linux_ipc.c"
int main(void){
    assert(linux_ipc_handled(29) == 1);
    assert(linux_ipc_handled(30) == 1);
    assert(linux_ipc_handled(31) == 1);
    assert(linux_ipc_handled(67) == 1);
    assert(linux_ipc_handled(0) == 0);
    assert(linux_ipc_handled(100) == 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_cleanup_pid(self):
        run_c(r'''
#include <assert.h>
#include "linux_ipc.h"
''' + IPC_STUBS + r'''
#include "linux_ipc.c"
int main(void){
    linux_ipc_reset();
    linux_ipc_cleanup_pid(42);
    return 0;
}
''', [], stub_gfx=True)


if __name__ == "__main__":
    unittest.main()