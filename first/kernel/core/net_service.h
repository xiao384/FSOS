#ifndef FSOS_NET_SERVICE_H
#define FSOS_NET_SERVICE_H
#include <stdint.h>

// SYS_NET ABI, mirrored in userland/fsos_syscall.h. No kernel pointers cross
// this boundary. Successful calls return the output byte count; errors < 0.
#define NET_SERVICE_STATUS 0
#define NET_SERVICE_DHCP   1
#define NET_SERVICE_UP     2
#define NET_SERVICE_DOWN   3
#define NET_SERVICE_DNS    4
#define NET_SERVICE_PING   5
#define NET_SERVICE_HTTP   6
#define NET_SERVICE_INPUT_MAX 512
#define NET_SERVICE_OUTPUT_MAX 4096

int64_t net_service_call(uint64_t operation, const char* user_input,
                         void* user_output, uint64_t capacity);
#endif
