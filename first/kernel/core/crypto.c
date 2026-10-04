// crypto.c - XTEA 对称加密实现 (见 crypto.h)
#include "crypto.h"
#include "kutil.h"
#include "kheap.h"
#include "vfs.h"
#include "syslog.h"
#include <stddef.h>

#define XTEA_DELTA 0x9E3779B9u

void crypto_key_from_pass(const char* pass, uint32_t k[4]){
    k[0]=k[1]=k[2]=k[3]=0;
    if(!pass) pass="";
    int i=0;
    while(*pass){
        // 简单可重现的混合: 轮转累加 + 多轮扩散
        uint32_t c = (uint32_t)(unsigned char)*pass;
        k[i&3] = (k[i&3] << 5) ^ (k[i&3] >> 3) ^ (c * 2654435761u) ^ (i*0x9E3779B9u);
        pass++; i++;
    }
    // 额外扩散轮, 提升口令->密钥的雪崩
    for(int r=0;r<8;r++){
        k[0]+= (k[1]<<4)^(k[1]+k[2])^(k[3]>>5);
        k[1]+= (k[2]<<4)^(k[2]+k[3])^(k[0]>>5);
        k[2]+= (k[3]<<4)^(k[3]+k[0])^(k[1]>>5);
        k[3]+= (k[0]<<4)^(k[0]+k[1])^(k[2]>>5);
    }
}

void crypto_xtea_enc(uint32_t k[4], uint32_t v[2]){
    uint32_t v0=v[0], v1=v[1], sum=0;
    for(int i=0;i<32;i++){
        sum += XTEA_DELTA;
        v0 += ((v1<<4) + k[0]) ^ (v1 + sum) ^ ((v1>>5) + k[1]);
        v1 += ((v0<<4) + k[2]) ^ (v0 + sum) ^ ((v0>>5) + k[3]);
    }
    v[0]=v0; v[1]=v1;
}

void crypto_xtea_dec(uint32_t k[4], uint32_t v[2]){
    uint32_t v0=v[0], v1=v[1], sum=0;
    // sum 终值 = 32 * DELTA
    sum = XTEA_DELTA * 32;
    for(int i=0;i<32;i++){
        v1 -= ((v0<<4) + k[2]) ^ (v0 + sum) ^ ((v0>>5) + k[3]);
        v0 -= ((v1<<4) + k[0]) ^ (v1 + sum) ^ ((v1>>5) + k[1]);
        sum -= XTEA_DELTA;
    }
    v[0]=v0; v[1]=v1;
}

int crypto_encrypt(const char* pass, const uint8_t* in, int inlen,
                   uint8_t* out, int* outlen){
    if(!in || inlen<0 || !out || !outlen) return -1;
    uint32_t k[4]; crypto_key_from_pass(pass, k);
    int pad = 8 - (inlen % 8); if(pad==0) pad=8;
    int total = inlen + pad;
    // 复制并 PKCS#7 填充
    uint8_t* buf = (uint8_t*)out;
    for(int i=0;i<inlen;i++) buf[i] = in[i];
    for(int i=inlen;i<total;i++) buf[i] = (uint8_t)pad;
    uint32_t iv[2] = {0,0};
    for(int off=0; off<total; off+=8){
        uint32_t blk[2];
        blk[0] = ((uint32_t)buf[off]<<24)|((uint32_t)buf[off+1]<<16)|((uint32_t)buf[off+2]<<8)|buf[off+3];
        blk[1] = ((uint32_t)buf[off+4]<<24)|((uint32_t)buf[off+5]<<16)|((uint32_t)buf[off+6]<<8)|buf[off+7];
        // CBC: 明文异或上一密文块
        blk[0]^=iv[0]; blk[1]^=iv[1];
        crypto_xtea_enc(k, blk);
        iv[0]=blk[0]; iv[1]=blk[1];
        buf[off]   = (uint8_t)(blk[0]>>24); buf[off+1] = (uint8_t)(blk[0]>>16);
        buf[off+2] = (uint8_t)(blk[0]>>8);  buf[off+3] = (uint8_t)(blk[0]);
        buf[off+4] = (uint8_t)(blk[1]>>24); buf[off+5] = (uint8_t)(blk[1]>>16);
        buf[off+6] = (uint8_t)(blk[1]>>8);  buf[off+7] = (uint8_t)(blk[1]);
    }
    *outlen = total;
    return 0;
}

int crypto_decrypt(const char* pass, const uint8_t* in, int inlen,
                   uint8_t* out, int* outlen){
    if(!in || inlen<8 || (inlen%8)!=0 || !out || !outlen) return -1;
    uint32_t k[4]; crypto_key_from_pass(pass, k);
    uint32_t iv[2]={0,0}, piv[2];
    uint8_t* buf=(uint8_t*)out;
    for(int off=0; off<inlen; off+=8){
        uint32_t blk[2];
        blk[0] = ((uint32_t)in[off]<<24)|((uint32_t)in[off+1]<<16)|((uint32_t)in[off+2]<<8)|in[off+3];
        blk[1] = ((uint32_t)in[off+4]<<24)|((uint32_t)in[off+5]<<16)|((uint32_t)in[off+6]<<8)|in[off+7];
        piv[0]=blk[0]; piv[1]=blk[1];
        crypto_xtea_dec(k, blk);
        blk[0]^=iv[0]; blk[1]^=iv[1];
        iv[0]=piv[0]; iv[1]=piv[1];
        buf[off]   = (uint8_t)(blk[0]>>24); buf[off+1] = (uint8_t)(blk[0]>>16);
        buf[off+2] = (uint8_t)(blk[0]>>8);  buf[off+3] = (uint8_t)(blk[0]);
        buf[off+4] = (uint8_t)(blk[1]>>24); buf[off+5] = (uint8_t)(blk[1]>>16);
        buf[off+6] = (uint8_t)(blk[1]>>8);  buf[off+7] = (uint8_t)(blk[1]);
    }
    int pad = buf[inlen-1];
    if(pad<1 || pad>8) return -1;
    *outlen = inlen - pad;
    return 0;
}

// ---- 文件级 (基于 VFS) ----
static int vfs_read_all(const char* path, uint8_t** out, int* outlen){
    vfs_stat_t st;
    if(vfs_stat("/", path, &st) != 0) return -1;
    int sz = (int)st.st_size;
    if(sz <= 0) return -1;
    uint8_t* buf = kmalloc(sz + 16);
    if(!buf) return -1;
    int fd = vfs_open("/", path, VFS_O_RDONLY, 0);
    if(fd < 0){ kfree(buf); return -1; }
    int got = 0;
    while(got < sz){
        int r = (int)vfs_read(fd, buf + got, sz - got);
        if(r <= 0) break;
        got += r;
    }
    vfs_close(fd);
    *out = buf; *outlen = got;
    return 0;
}

int crypto_file_encrypt(const char* path, const char* pass){
    uint8_t* data; int len;
    if(vfs_read_all(path, &data, &len) != 0) return -1;
    uint8_t* enc = kmalloc(len + 16);
    int enclen = 0;
    crypto_encrypt(pass, data, len, enc, &enclen);
    char ep[VFS_PATH_MAX]; k_strncpy(ep, path, sizeof(ep));
    k_strncpy(ep + k_strlen(ep), ".enc", sizeof(ep) - k_strlen(ep));
    int fd = vfs_open("/", ep, VFS_O_WRONLY|VFS_O_CREAT|VFS_O_TRUNC, 0600);
    int r = -1;
    if(fd >= 0){ if(vfs_write(fd, enc, enclen) == enclen) r = 0; vfs_close(fd); }
    kfree(data); kfree(enc);
    if(r==0) syslog(SYSLOG_SECURITY, "crypto: encrypted %s -> %s", path, ep);
    return r;
}

int crypto_file_decrypt(const char* path_enc, const char* pass, const char* outpath){
    uint8_t* data; int len;
    if(vfs_read_all(path_enc, &data, &len) != 0) return -1;
    uint8_t* dec = kmalloc(len + 16);
    int declen = 0;
    int r = crypto_decrypt(pass, data, len, dec, &declen);
    if(r == 0){
        int fd = vfs_open("/", outpath, VFS_O_WRONLY|VFS_O_CREAT|VFS_O_TRUNC, 0600);
        if(fd >= 0){ if(vfs_write(fd, dec, declen) == declen) r = 0; else r = -1; vfs_close(fd); }
        else r = -1;
    }
    kfree(data); kfree(dec);
    if(r==0) syslog(SYSLOG_SECURITY, "crypto: decrypted %s -> %s", path_enc, outpath);
    return r;
}
