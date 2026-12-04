"""Execute the real VFS with a bounded in-memory disk adapter."""
import unittest

from test_gui_framework import run_c


ADAPTER = r'''
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "vfs.c"

static unsigned char disk[FS_MAX_SIZE];
static int disk_len, fail_read, short_read, fail_write, fail_alloc, writes;
static int home_children, fail_list, remove_result, removes, renames;
static uint32_t written_dir;
static char written_name[VFS_NAME_MAX];
void* kmalloc(size_t n) {
    assert(n <= FS_MAX_SIZE + 1);
    if (fail_alloc) return 0;
    void* p=malloc(n);
    assert(p); memset(p, 0xA5, n); return p;
}
void kfree(void* p) { free(p); }
int fs_list_in(uint32_t d, char names[][FS_NAME_SZ], uint8_t types[], int max) {
    if (d == 1234) {
        if (fail_list) return -2;
        if (home_children) { assert(max>=1); strcpy(names[0],"child"); types[0]=FS_TYPE_FILE; return 1; }
        return 0;
    }
    if (d != LBA_FS_DIR) return 0;
    assert(max>=2);
    strcpy(names[0], "home"); types[0]=FS_TYPE_DIR;
    strcpy(names[1], "file"); types[1]=FS_TYPE_FILE;
    return 2;
}
int fs_mkdir(uint32_t d, const char* n) { (void)d; (void)n; return 0; }
uint32_t fs_subdir_lba(uint32_t d, const char* n) { (void)d; (void)n; return 1234; }
int fs_size_in(uint32_t d, const char* n) { (void)d; (void)n; return disk_len; }
int fs_read_any_in(uint32_t d, const char* n, char* b, int cap) {
    (void)d; (void)n;
    if (fail_read) return -2;
    int len=short_read ? short_read : disk_len;
    if (len>cap-1) len=cap-1;
    memcpy(b,disk,len); b[len]=0; return len;
}
int fs_read_in(uint32_t d, const char* n, char* b, int cap) {
    return fs_read_any_in(d,n,b,cap);
}
int fs_write_in(uint32_t d, const char* n, const char* b) {
    written_dir=d; strcpy(written_name,n);
    if (fail_write) return -2;
    disk_len=(int)strlen(b); memcpy(disk,b,disk_len); writes++; return 0;
}
int fs_write_bin_in(uint32_t d, const char* n, const char* b, int len) {
    assert(len>=0 && len<=FS_MAX_SIZE-4);
    written_dir=d; strcpy(written_name,n);
    if (fail_write) return -2;
    memcpy(disk,b,len); disk_len=len; writes++; return 0;
}
int fs_remove_in(uint32_t d,const char* n) { (void)d;(void)n;return 0; }
int fs_rename_in(uint32_t d,const char* a,const char* b) { (void)d;(void)a;(void)b;renames++;return 0; }
int fs_rmdir(uint32_t d,const char* n) { (void)d;(void)n;removes++;return remove_result; }
void devfs_init(void) {}
int devfs_find(const char* n) { (void)n;return -1; }
int devfs_read(int h,void* b,int n) { (void)h;(void)b;(void)n;return 0; }
int devfs_write(int h,const void* b,int n) { (void)h;(void)b;return n; }
int procfs_open(const char* n) { (void)n;return -1; }
int procfs_read(int h,void* b,int n) { (void)h;(void)b;(void)n;return 0; }
int procfs_close(int h) { (void)h;return 0; }
int sysfs_open(const char* n) { (void)n;return -1; }
int sysfs_read(int h,void* b,int n) { (void)h;(void)b;(void)n;return 0; }
int sysfs_close(int h) { (void)h;return 0; }
static void setup(void) {
    memcpy(disk,"old",3); disk_len=3;
    fail_read=short_read=fail_write=fail_alloc=writes=0;
    home_children=fail_list=remove_result=removes=renames=0;
    vfs_init();
}
'''


class TestVfsBoundaries(unittest.TestCase):
    def test_relative_paths_parent_components_and_no_truncation(self):
        run_c(ADAPTER + r'''
int main(void) {
    setup(); char out[VFS_PATH_MAX];
    assert(vfs_abs_path("/home", ".", out, sizeof out)==0);
    assert(!strcmp(out,"/home"));
    assert(vfs_abs_path("/home", "../file", out, sizeof out)==0);
    assert(!strcmp(out,"/file"));
    assert(path_abs("/a/b/c","../../d",out,sizeof out)==0);
    assert(!strcmp(out,"/a/d"));
    assert(path_abs("/a/b/c","../../../../d//./",out,sizeof out)==0);
    assert(!strcmp(out,"/d"));
    int fd=vfs_open("/home","log",VFS_O_CREAT|VFS_O_RDWR,0644);
    assert(fd>=0 && written_dir==1234 && !strcmp(written_name,"log"));
    assert(vfs_close(fd)==0);
    assert(vfs_open("/", "", 0, 0)==VFS_ENOENT);
    assert(vfs_open("/", 0, 0, 0)==VFS_EINVAL);
    char huge[VFS_PATH_MAX+128]; memset(huge,'x',sizeof huge); huge[0]='/';
    huge[sizeof huge-1]=0;
    strcpy(out,"unchanged");
    assert(path_abs("/",huge,out,sizeof out)==VFS_ENAMETOOLONG);
    assert(!strcmp(out,"unchanged"));
    assert(vfs_open("/",huge,VFS_O_CREAT,0644)==VFS_ENAMETOOLONG);
    char component[VFS_NAME_MAX+2]; memset(component,'x',sizeof component);
    component[0]='/'; component[sizeof component-1]=0;
    assert(path_abs("/",component,out,sizeof out)==VFS_ENAMETOOLONG);
    char cwd[VFS_PATH_MAX]; memset(cwd,'a',sizeof cwd); cwd[sizeof cwd-1]=0;
    for(int i=0;i<250;i+=50) cwd[i]='/';
    assert(path_abs(cwd,"another",out,sizeof out)==VFS_ENAMETOOLONG);
    char small[3]={'A','B','C'};
    assert(path_abs("/","/file",small,sizeof small)==VFS_ENAMETOOLONG);
    assert(small[0]=='A' && small[2]=='C');
    return 0;
}
''', [], stub_gfx=False)

    def test_binary_overwrite_and_seek_gap_preserve_exact_bytes(self):
        run_c(ADAPTER + r'''
int main(void) {
    setup(); int fd=vfs_open("/","file",VFS_O_RDWR,0); assert(fd>=0);
    assert(vfs_lseek(fd,1,0)==1);
    const unsigned char data[]={0,'X'};
    assert(vfs_write(fd,data,sizeof data)==2);
    assert(disk_len==3 && disk[0]=='o' && disk[1]==0 && disk[2]=='X');
    assert(vfs_lseek(fd,6,0)==6);
    assert(vfs_write(fd,"Z",1)==1);
    assert(disk_len==7 && disk[3]==0 && disk[4]==0 && disk[5]==0 && disk[6]=='Z');
    unsigned char out[10]; memset(out,0xCC,sizeof out);
    assert(vfs_lseek(fd,0,0)==0 && vfs_read(fd,out,sizeof out)==7);
    assert(!memcmp(out,disk,7) && out[7]==0xCC);
    assert(vfs_close(fd)==0);
    return 0;
}
''', [], stub_gfx=False)

    def test_failed_io_does_not_advance_or_replace_file(self):
        run_c(ADAPTER + r'''
int main(void) {
    setup(); int fd=vfs_open("/","/file",VFS_O_RDWR,0); assert(fd>=0);
    assert(vfs_lseek(fd,1,0)==1);
    for(int mode=0;mode<4;mode++) {
        fail_read=mode==0; short_read=mode==1 ? 1 : 0;
        fail_write=mode==2; fail_alloc=mode==3;
        assert(vfs_write(fd,"Z",1)==(mode==3 ? VFS_ENOSPC : VFS_EIO));
        assert(vfs_lseek(fd,0,1)==1);
        vfs_stat_t st; assert(vfs_fstat(fd,&st)==0 && st.st_size==3);
        assert(disk_len==3 && !memcmp(disk,"old",3) && writes==0);
    }
    fail_read=fail_write=fail_alloc=0; short_read=1;
    assert(vfs_lseek(fd,0,0)==0);
    unsigned char out[8]; memset(out,0xCC,sizeof out);
    assert(vfs_read(fd,out,sizeof out)==1);
    assert(out[0]=='o' && out[1]==0xCC);
    assert(vfs_lseek(fd,0,1)==1);
    assert(vfs_read(fd,out,sizeof out)==0);
    return 0;
}
''', [], stub_gfx=False)

    def test_seek_and_length_overflow_are_rejected_before_copy(self):
        run_c(ADAPTER + r'''
int main(void) {
    setup(); int fd=vfs_open("/","/file",VFS_O_RDWR,0); assert(fd>=0);
    assert(vfs_lseek(fd,-1,0)==VFS_EINVAL);
    assert(vfs_lseek(fd,0,3)==VFS_EINVAL);
    assert(vfs_lseek(fd,0,1)==0);
    assert(vfs_lseek(fd,INT64_MAX,0)==INT64_MAX);
    assert(vfs_lseek(fd,1,1)==VFS_EINVAL);
    assert(vfs_lseek(fd,0,1)==INT64_MAX);
    assert(vfs_lseek(fd,INT64_MIN,1)==VFS_EINVAL);
    assert(vfs_write(fd,"x",1)==VFS_EFBIG);
    assert(vfs_write(fd,0,0)==0 && disk_len==3);
    assert(vfs_lseek(fd,UINT32_MAX,0)==UINT32_MAX);
    assert(vfs_write(fd,"xx",2)==VFS_EFBIG);
    assert(vfs_lseek(fd,0,0)==0);
    assert(vfs_write(fd,"x",SIZE_MAX)==VFS_EFBIG);
    assert(vfs_lseek(fd,FS_MAX_SIZE-5,0)==FS_MAX_SIZE-5);
    assert(vfs_write(fd,"x",1)==1 && disk_len==FS_MAX_SIZE-4);
    assert(vfs_write(fd,"x",1)==VFS_EFBIG);
    assert(vfs_lseek(fd,0,1)==FS_MAX_SIZE-4);
    return 0;
}
''', [], stub_gfx=False)

    def test_append_uses_current_shared_file_length(self):
        run_c(ADAPTER + r'''
int main(void) {
    setup(); int first=vfs_open("/","/file",VFS_O_WRONLY|VFS_O_APPEND,0);
    int second=vfs_open("/","/file",VFS_O_WRONLY|VFS_O_APPEND,0);
    assert(first>=0 && second>=0);
    assert(vfs_write(first,"A",1)==1);
    assert(vfs_lseek(second,0,0)==0);
    assert(vfs_write(second,"B",1)==1);
    assert(disk_len==5 && !memcmp(disk,"oldAB",5));
    assert(vfs_lseek(second,0,1)==5);
    return 0;
}
''', [], stub_gfx=False)

    def test_directory_cursor_survives_small_buffers_and_rewinds(self):
        run_c(ADAPTER + r'''
int main(void) {
    setup(); int fd=vfs_open("/","/",VFS_O_RDONLY|VFS_O_DIRECTORY,0);
    assert(fd>=0);
    unsigned char buf[64]; memset(buf,0xCC,sizeof buf);
    assert(vfs_getdents_ofd(fd,buf,0)==VFS_EINVAL);
    assert(vfs_getdents_ofd(fd,buf,23)==VFS_EINVAL);
    assert(vfs_lseek(fd,0,1)==0 && buf[0]==0xCC);
    assert(vfs_getdents_ofd(fd,buf,24)==24);
    assert(!strcmp((char*)buf+19,"home") && buf[24]==0xCC);
    assert(*(uint64_t*)(buf+8)==1 && vfs_lseek(fd,0,1)==1);
    assert(vfs_getdents_ofd(fd,buf,23)==VFS_EINVAL);
    assert(vfs_lseek(fd,0,1)==1);
    assert(vfs_getdents_ofd(fd,buf,24)==24);
    assert(!strcmp((char*)buf+19,"file") && *(uint64_t*)(buf+8)==2);
    assert(vfs_getdents_ofd(fd,buf,sizeof buf)==0);
    assert(vfs_lseek(fd,0,0)==0);
    assert(vfs_getdents_ofd(fd,buf,sizeof buf)==48);
    assert(!strcmp((char*)buf+19,"home") && !strcmp((char*)buf+24+19,"file"));
    assert(vfs_getdents_ofd(fd,buf,sizeof buf)==0);
    return 0;
}
''', [], stub_gfx=False)

    def test_cross_directory_rename_has_no_disk_or_namespace_effect(self):
        run_c(ADAPTER + r'''
int main(void) {
    setup(); vfs_stat_t original, after;
    assert(vfs_stat("/","/file",&original)==0);
    assert(vfs_rename("/","/file","/home/moved")==VFS_EXDEV);
    assert(renames==0 && writes==0 && disk_len==3 && !memcmp(disk,"old",3));
    assert(vfs_stat("/","/file",&after)==0 && after.st_ino==original.st_ino);
    assert(vfs_stat("/","/home/moved",&after)==VFS_ENOENT);
    assert(vfs_rename("/","/file","/renamed")==0 && renames==1);
    assert(vfs_stat("/","/file",&after)==VFS_ENOENT);
    assert(vfs_stat("/","/renamed",&after)==0 && after.st_ino==original.st_ino);
    return 0;
}
''', [], stub_gfx=False)

    def test_rmdir_checks_unvisited_directory_before_deleting(self):
        run_c(ADAPTER + r'''
int main(void) {
    setup(); home_children=1;
    vnode_t* home=find_kid(g_root,"home");
    assert(home && !home->enumerated && home->nkids==0);
    assert(vfs_rmdir("/","/home")==VFS_ENOTEMPTY && removes==0);
    vfs_stat_t st;
    assert(vfs_stat("/","/home/child",&st)==0 && st.st_size==3);
    return 0;
}
''', [], stub_gfx=False)

    def test_rmdir_propagates_list_and_delete_failure_without_detaching(self):
        run_c(ADAPTER + r'''
int main(void) {
    setup(); fail_list=1;
    vnode_t* home=find_kid(g_root,"home");
    assert(vfs_rmdir("/","/home")==VFS_EIO && removes==0);
    assert(home && !home->enumerated && find_kid(g_root,"home")==home);
    fail_list=0; remove_result=-2;
    assert(vfs_rmdir("/","/home")==VFS_EIO && removes==1);
    assert(find_kid(g_root,"home")==home);
    remove_result=-1;
    assert(vfs_rmdir("/","/home")==VFS_ENOENT && removes==2);
    assert(find_kid(g_root,"home")==home);
    remove_result=0;
    assert(vfs_rmdir("/","/home")==0 && removes==3);
    assert(!find_kid(g_root,"home"));
    return 0;
}
''', [], stub_gfx=False)


if __name__ == "__main__":
    unittest.main()
