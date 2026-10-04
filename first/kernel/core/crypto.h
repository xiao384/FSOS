// crypto.h - 数据加密 (安全支柱: 数据保密)
//
// 采用 XTEA (64-bit 分组, 128-bit 密钥, 32 轮) 的对称加密, 用于静态数据加密。
// 密钥由口令派生 (非哈希存储口令, 符合项目"密码不哈希"的既定策略; 此处仅用于
// 派生加密密钥, 与账户口令存储无关)。提供缓冲区级与文件级加解密接口。
//
// !! 安全属性说明 (请勿高估本模块) !!
// 本实现只提供"防肩窥级"的静态数据混淆, 不构成现代意义上的保密性:
//   1) IV 固定为全零且无随机数源 -> 相同明文恒定产生相同密文, 会泄露"哪些块相等"
//      以及文件内容是否变化; 同一口令加密两份相同文件得到完全相同的字节。
//   2) 无任何完整性校验/MAC -> 密文可被篡改, 解密方无法察觉 (可延性)。
//   3) crypto_key_from_pass 是 8 轮加性混合, 不是口令 KDF (无盐、无迭代拉伸),
//      弱口令可被离线暴力枚举。
//   4) 解密只做格式校验 (长度、填充值范围), 不能区分"正确口令"与"恰好格式合法的
//      垃圾" —— 没有认证就无法可靠判断口令是否正确。
//   5) 默认关闭: /etc/fsos.conf 的 encryption 键默认值为 "0" (见 config.c)。
// 如需真正的机密性, 应替换为带认证的 AEAD 方案 (随机 nonce + 真实 KDF), 而不是
// 在本实现上叠加。当前用途仅限演示与低价值数据的静态混淆。
#ifndef CRYPTO_H
#define CRYPTO_H
#include <stdint.h>

// 由口令派生 128-bit 密钥写入 k[4]
void crypto_key_from_pass(const char* pass, uint32_t k[4]);
// 单 64-bit 分组加/解密 (原地)
void crypto_xtea_enc(uint32_t k[4], uint32_t v[2]);
void crypto_xtea_dec(uint32_t k[4], uint32_t v[2]);

// 缓冲区加/解密 (CBC 链接模式, IV 固定为全零, PKCS#7 填充到 8 字节边界)
// 注意: out 必须 >= inlen + 8 —— 加密会写入最多 8 字节填充, 而本接口没有接收
// out 容量, 无法在内部校验, 缓冲区不足会直接越界写。调用方必须自行保证。
// *outlen 返回密文/明文长度。返回 0 成功, -1 失败 (格式非法/参数为空)。
int  crypto_encrypt(const char* pass, const uint8_t* in, int inlen,
                    uint8_t* out, int* outlen);
int  crypto_decrypt(const char* pass, const uint8_t* in, int inlen,
                    uint8_t* out, int* outlen);

// 文件级: 读取 path 内容加密后写入 path+".enc"; 解密 writeback 到 outpath。
int  crypto_file_encrypt(const char* path, const char* pass);
int  crypto_file_decrypt(const char* path_enc, const char* pass, const char* outpath);

#endif // CRYPTO_H
