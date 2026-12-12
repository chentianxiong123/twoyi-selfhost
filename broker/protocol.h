#ifndef AGENT_GUEST_BROKER_PROTOCOL_H
#define AGENT_GUEST_BROKER_PROTOCOL_H

#include <stdint.h>

#define GB_MAGIC 0x47425231u /* GBR1 */
#define GB_VERSION 1u
#define GB_MAX_PAYLOAD (64u * 1024u)
#define GB_MAX_NAME 63u

enum gb_type {
    GB_REGISTER = 1,
    GB_REGISTERED = 2,
    GB_LOOKUP = 3,
    GB_HANDLE = 4,
    GB_CALL = 5,
    GB_TXN = 6,
    GB_REPLY = 7,
    GB_CALL_RESULT = 8,
    GB_ERROR = 9,
};

/* Host-local protocol: one complete header and payload per SOCK_SEQPACKET. */
struct gb_header {
    uint32_t magic;
    uint16_t version;
    uint16_t type;
    uint32_t payload_len;
    int32_t status;
    uint64_t request_id;
};

struct gb_call_prefix {
    int32_t handle;
    uint32_t data_len;
};

struct gb_txn_prefix {
    int32_t caller_pid;
    uint32_t caller_uid;
    uint32_t data_len;
};

#endif
