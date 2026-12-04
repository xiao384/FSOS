"""chrome_browser_complete T1.1: ELF 来源抽象层 linux_blob 单元测试."""
import shutil
import unittest

from test_gui_framework import run_c


STUBS = r'''
#include <assert.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "linux_blob.h"
#include "layout.h"

void syslog(int level, const char* fmt, ...) { (void)level; (void)fmt; }

#define DISK_BASE 30000
static uint8_t g_disk[256 * 512];
static uint8_t g_busy_hdr[512], g_busy_data[2048];
static int g_busy_error;
int ata_read_sectors(uint32_t lba, uint8_t count, void* buf) {
    if (lba == LBA_BIGBIN_HDR) {
        if (g_busy_error) return -1;
        assert(count == 1); memcpy(buf, g_busy_hdr, 512); return 0;
    }
    if (lba >= LBA_BIGBIN && lba < LBA_BIGBIN + 4) {
        if (g_busy_error) return -1;
        assert((lba - LBA_BIGBIN + count) <= 4);
        memcpy(buf, g_busy_data + (lba - LBA_BIGBIN) * 512, count * 512); return 0;
    }
    if (lba < DISK_BASE) return -1;
    uint32_t off = (lba - DISK_BASE) * 512u;
    assert(off + (uint32_t)count * 512 <= sizeof(g_disk));
    for (int i = 0; i < (int)count * 512; i++) ((uint8_t*)buf)[i] = g_disk[off + i];
    return 0;
}

static uint64_t g_vfs_size;
static int g_vfs_ls, g_vfs_ls_error;
int vfs_open(const char* cwd, const char* path, int flags, int mode) {
    (void)cwd; (void)flags; (void)mode;
    if (!strcmp(path, "/bin/ls")) {
        if (g_vfs_ls_error) return g_vfs_ls_error;
        if (g_vfs_ls) return 8;
    }
    if (!strcmp(path, "/lib/libX11.so.6")) return 7;
    return -2;
}
ssize_t vfs_read(int ofd, void* buf, size_t len) {
    (void)ofd;
    if (len > g_vfs_size) len = (size_t)g_vfs_size;
    for (size_t i = 0; i < len; i++) ((uint8_t*)buf)[i] = (uint8_t)i;
    return (ssize_t)len;
}
int vfs_close(int ofd) { (void)ofd; return 0; }
off_t vfs_lseek(int ofd, off_t off, int whence) { (void)ofd; (void)whence; return off; }
int vfs_stat(const char* cwd, const char* path, vfs_stat_t* st) {
    (void)cwd;
    if (!strcmp(path, "/bin/ls") && g_vfs_ls) {
        memset(st, 0, sizeof(*st)); st->st_size = 21;
        st->st_mode = VFS_S_IFREG | 0700; return 0;
    }
    if (!strcmp(path, "/lib/libX11.so.6")) { st->st_size = g_vfs_size; return 0; }
    return -2;
}

#include "linux_blob.c"

static void put_header(uint32_t count) {
    memset(g_disk, 0, 512);
    g_disk[0]='F'; g_disk[1]='S'; g_disk[2]='C'; g_disk[3]='H';
    for (int i = 0; i < 4; i++) g_disk[4 + i] = (uint8_t)(count >> (i * 8));
}
static void put_entry(int idx, const char* name, uint64_t size, uint32_t lba) {
    uint8_t* p = g_disk + 512 + idx * 272;
    memset(p, 0, 272);
    strcpy((char*)p, name);
    for (int i = 0; i < 8; i++) p[256 + i] = (uint8_t)(size >> (i * 8));
    for (int i = 0; i < 4; i++) p[264 + i] = (uint8_t)(lba >> (i * 8));
}
static void put_busybox(void) {
    memset(g_busy_hdr, 0, sizeof(g_busy_hdr));
    memcpy(g_busy_hdr, "FSBI", 4); g_busy_hdr[5] = 8; /* 2048 bytes */
    memset(g_busy_data, 0, sizeof(g_busy_data));
    memcpy(g_busy_data, "\177ELF", 4);
    g_busy_data[4] = 2; g_busy_data[5] = 1; g_busy_data[6] = 1;
    g_busy_data[16] = 3; g_busy_data[18] = 62; g_busy_data[20] = 1;
    g_busy_data[52] = 64;
}
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestLinuxBlob(unittest.TestCase):

    def test_manifest_load_and_disk_hit(self):
        run_c(STUBS + r'''
int main(void){
    put_header(1);
    put_entry(0, "/opt/chrome/chrome", 0x100000, 30200);
    linux_blob_reset();
    assert(linux_blob_manifest_load() == 0);
    assert(linux_blob_manifest()->count == 1);
    assert(linux_blob_exists("/opt/chrome/chrome") == 1);
    linux_blob_t b;
    assert(linux_blob_open("/opt/chrome/chrome", &b) == 0);
    assert(b.kind == LINUX_BLOB_DISK);
    assert(b.lba == 30200);
    assert(linux_blob_size(&b) == 0x100000);
    return 0;
}
''', [], stub_gfx=True)

    def test_vfs_fallback_when_manifest_miss(self):
        run_c(STUBS + r'''
int main(void){
    put_header(0);
    g_vfs_size = 1000;
    linux_blob_reset();
    linux_blob_manifest_load();
    linux_blob_t b;
    assert(linux_blob_open("/lib/libX11.so.6", &b) == 0);
    assert(b.kind == LINUX_BLOB_VFS);
    assert(linux_blob_size(&b) == 1000);
    linux_blob_close(&b);
    assert(b.kind == LINUX_BLOB_NONE);
    return 0;
}
''', [], stub_gfx=True)

    def test_read_past_end_returns_error(self):
        run_c(STUBS + r'''
int main(void){
    put_header(1);
    put_entry(0, "/opt/chrome/chrome", 4096, 30200);
    linux_blob_reset();
    linux_blob_manifest_load();
    linux_blob_t b;
    assert(linux_blob_open("/opt/chrome/chrome", &b) == 0);
    uint8_t buf[16];
    assert(linux_blob_read(&b, 4096, buf, 16) < 0);
    assert(linux_blob_read(&b, 8192, buf, 16) < 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_size_matches_manifest(self):
        run_c(STUBS + r'''
int main(void){
    put_header(1);
    put_entry(0, "/opt/chrome/chrome", 123456, 30200);
    linux_blob_reset();
    linux_blob_manifest_load();
    linux_blob_t b;
    assert(linux_blob_open("/opt/chrome/chrome", &b) == 0);
    assert(linux_blob_size(&b) == 123456);
    assert(linux_blob_size(&b) == linux_blob_manifest()->entries[0].size);
    return 0;
}
''', [], stub_gfx=True)

    def test_disk_streaming_read_unaligned(self):
        run_c(STUBS + r'''
int main(void){
    put_header(1);
    put_entry(0, "/data", 2048, 30200);
    for (int i = 0; i < 2048; i++) g_disk[(30200 - 30000) * 512 + i] = (uint8_t)(i & 0xFF);
    linux_blob_reset();
    linux_blob_manifest_load();
    linux_blob_t b;
    assert(linux_blob_open("/data", &b) == 0);
    uint8_t buf[100];
    assert(linux_blob_read(&b, 5, buf, 100) == 100);
    for (int i = 0; i < 100; i++) assert(buf[i] == (uint8_t)((5 + i) & 0xFF));
    return 0;
}
''', [], stub_gfx=True)

    def test_missing_file_open_returns_enoent(self):
        run_c(STUBS + r'''
int main(void){
    put_header(0);
    g_vfs_size = 0;
    linux_blob_reset();
    linux_blob_manifest_load();
    linux_blob_t b;
    assert(linux_blob_open("/no/such/file", &b) == -2);
    assert(linux_blob_exists("/no/such/file") == 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_real_busybox_command_paths_use_bounded_raw_image(self):
        run_c(STUBS + r'''
int main(void) {
    put_header(0); put_busybox(); linux_blob_reset();
    const char* names[] = {"/bin/busybox", "/bin/sh", "/bin/ash", "/bin/ls",
        "/usr/bin/grep", "/usr/bin/wc", "/sbin/sync", "/usr/sbin/hostname"};
    for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        linux_blob_t b;
        memset(&b, 0x55, sizeof(b));
        assert(linux_blob_open(names[i], &b) == 0);
        assert(b.kind == LINUX_BLOB_DISK && b.lba == LBA_BIGBIN);
        assert(b.size == 2048 && b.ofd == -1 && b.mem == 0);
        assert(!strcmp(b.path, names[i]));
        uint8_t elf[4];
        assert(linux_blob_read(&b, 0, elf, sizeof(elf)) == 4);
        assert(!memcmp(elf, "\177ELF", 4));
        assert(linux_blob_exists(names[i]) == 1);
        linux_blob_close(&b);
    }
    return 0;
}
''', [], stub_gfx=True)

    def test_unknown_and_noninstalled_paths_do_not_launch_busybox(self):
        run_c(STUBS + r'''
int main(void) {
    put_header(0); put_busybox(); linux_blob_reset();
    const char* bad[] = {"/bin/ssh", "/usr/bin/code", "/bin/not-installed",
        "/tmp/ls", "/home/sh", "ls", "bin/ls", "/bin/ls/extra", "/bin/",
        "/bin//ls", "/bin/../tmp/ls", "/usr/bin/ls-backup", "/binary/ls"};
    for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        linux_blob_t b;
        assert(linux_blob_open(bad[i], &b) == -2);
        assert(b.kind == LINUX_BLOB_NONE && b.ofd == -1);
        assert(linux_blob_exists(bad[i]) == 0);
    }
    return 0;
}
''', [], stub_gfx=True)

    def test_busybox_header_size_machine_and_io_fail_closed(self):
        run_c(STUBS + r'''
int main(void) {
    put_header(0); put_busybox(); linux_blob_reset(); linux_blob_t b;
    g_busy_hdr[0] = 0;
    assert(linux_blob_open("/bin/sh", &b) == -2);
    put_busybox(); g_busy_hdr[5] = 0; g_busy_hdr[4] = 63;
    assert(linux_blob_open("/bin/sh", &b) == -8);
    put_busybox(); memset(g_busy_hdr + 4, 255, 4);
    assert(linux_blob_open("/bin/sh", &b) == -8);
    put_busybox(); g_busy_data[18] = 3;
    assert(linux_blob_open("/bin/sh", &b) == -8);
    put_busybox(); g_busy_data[16] = 1;
    assert(linux_blob_open("/bin/sh", &b) == -8);
    put_busybox(); g_busy_data[4] = 1;
    assert(linux_blob_open("/bin/sh", &b) == -8);
    put_busybox(); g_busy_error = 1;
    assert(linux_blob_open("/bin/sh", &b) == -5);
    assert(b.kind == LINUX_BLOB_NONE);
    g_busy_error = 0; put_busybox(); g_busy_data[16] = 2;
    assert(linux_blob_open("/bin/sh", &b) == 0); /* static ET_EXEC too */
    return 0;
}
''', [], stub_gfx=True)

    def test_installed_files_and_manifest_take_priority(self):
        run_c(STUBS + r'''
int main(void) {
    put_header(0); put_busybox(); linux_blob_reset(); linux_blob_t b;
    g_vfs_ls = 1;
    assert(linux_blob_open("/bin/ls", &b) == 0);
    assert(b.kind == LINUX_BLOB_VFS && b.size == 21);
    linux_blob_close(&b);
    g_vfs_ls_error = -13;
    assert(linux_blob_open("/bin/ls", &b) == -13);
    g_vfs_ls_error = -2;
    assert(linux_blob_open("/bin/ls", &b) == -2); /* existing but unopenable */
    g_vfs_ls_error = 0;
    put_header(1); put_entry(0, "/bin/ls", 4096, 30200); linux_blob_reset();
    assert(linux_blob_open("/bin/ls", &b) == 0);
    assert(b.kind == LINUX_BLOB_DISK && b.lba == 30200 && b.size == 4096);
    return 0;
}
''', [], stub_gfx=True)

    def test_stat_supports_shell_path_search_and_preserves_vfs_metadata(self):
        run_c(STUBS + r'''
int main(void) {
    put_header(0); put_busybox(); linux_blob_reset(); vfs_stat_t s, t;
    memset(&s, 0xff, sizeof(s));
    assert(linux_blob_stat("/bin/sh", &s) == 0);
    assert(s.st_mode == (VFS_S_IFREG | 0555));
    assert(s.st_size == 2048 && s.st_blocks == 4 && s.st_nlink == 1);
    assert(s.st_uid == 0 && s.st_gid == 0 && s.__reserved[2] == 0);
    assert(linux_blob_stat("/bin/sh", &t) == 0 && s.st_ino == t.st_ino);
    assert(linux_blob_stat("/usr/bin/code", &s) == -2);
    g_vfs_ls = 1;
    assert(linux_blob_stat("/bin/ls", &s) == 0);
    assert(s.st_mode == (VFS_S_IFREG | 0700) && s.st_size == 21);
    return 0;
}
''', [], stub_gfx=True)


if __name__ == "__main__":
    unittest.main()
