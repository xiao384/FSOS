// sec_keyring.h - K3-T4 最小密钥槽
#ifndef SEC_KEYRING_H
#define SEC_KEYRING_H

#include <stdint.h>

#define KEY_SLOTS 8
#define KEY_MAX_BYTES 32

int key_put(int slot, const void* data, uint32_t len);
int key_read(int slot, void* out, uint32_t cap);
int key_destroy(int slot);

#endif // SEC_KEYRING_H