// config.h - 系统配置 (自由度支柱: 灵活可配置)
//
// 键值配置, 持久化到 /etc/fsos.conf (文本 "key=value" 每行一条)。提供字符串/
// 整数/布尔读写与遍历接口, 供"设置/安全中心"等应用自定义系统行为。
#ifndef CONFIG_H
#define CONFIG_H
#include <stdint.h>

void config_init(void);
const char* config_get(const char* key);          // 未找到返回 NULL
int  config_get_int(const char* key, int def);
int  config_get_bool(const char* key, int def);   // "1/t/y/T/Y" => 1
int  config_set(const char* key, const char* val);// 内存+磁盘, 返回 0
int  config_set_int(const char* key, int v);

int  config_count(void);
const char* config_key(int i);
const char* config_val(int i);

#endif // CONFIG_H
