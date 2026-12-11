#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <canard.h>


#define PUNDERWORKS_COMMAND_TEXT_RESPONSE_MAX_SIZE 102
#define PUNDERWORKS_COMMAND_TEXT_RESPONSE_SIGNATURE (0x8A44332CDE1B1050ULL)
#define PUNDERWORKS_COMMAND_TEXT_RESPONSE_ID 232

#define PUNDERWORKS_COMMAND_TEXT_RESPONSE_RESULT_OK 0
#define PUNDERWORKS_COMMAND_TEXT_RESPONSE_RESULT_UNKNOWN 1
#define PUNDERWORKS_COMMAND_TEXT_RESPONSE_RESULT_BUSY 2
#define PUNDERWORKS_COMMAND_TEXT_RESPONSE_RESULT_REFUSED 3
#define PUNDERWORKS_COMMAND_TEXT_RESPONSE_RESULT_INVALID 4

#if defined(__cplusplus) && defined(DRONECAN_CXX_WRAPPERS)
class punderworks_command_Text_cxx_iface;
#endif

struct punderworks_command_TextResponse {
#if defined(__cplusplus) && defined(DRONECAN_CXX_WRAPPERS)
    using cxx_iface = punderworks_command_Text_cxx_iface;
#endif
    uint8_t result;
    struct { uint8_t len; uint8_t data[100]; }reply;
};

#ifdef __cplusplus
extern "C"
{
#endif

uint32_t _punderworks_command_TextResponse_encode(struct punderworks_command_TextResponse* msg, uint8_t* buffer
#if CANARD_ENABLE_TAO_OPTION
    , bool tao
#endif
);
bool _punderworks_command_TextResponse_decode(const CanardRxTransfer* transfer, struct punderworks_command_TextResponse* msg);

static inline uint32_t punderworks_command_TextResponse_encode(struct punderworks_command_TextResponse* msg, uint8_t* buffer
#if CANARD_ENABLE_TAO_OPTION
    , bool tao
#endif
) {

    return _punderworks_command_TextResponse_encode(msg, buffer
#if CANARD_ENABLE_TAO_OPTION
    , tao
#endif
    );

}

static inline bool punderworks_command_TextResponse_decode(const CanardRxTransfer* transfer, struct punderworks_command_TextResponse* msg) {

    return _punderworks_command_TextResponse_decode(transfer, msg);

}

#if defined(CANARD_DSDLC_INTERNAL)
static inline void __punderworks_command_TextResponse_encode(uint8_t* buffer, uint32_t* bit_ofs, struct punderworks_command_TextResponse* msg, bool tao);
static inline bool __punderworks_command_TextResponse_decode(const CanardRxTransfer* transfer, uint32_t* bit_ofs, struct punderworks_command_TextResponse* msg, bool tao);
void __punderworks_command_TextResponse_encode(uint8_t* buffer, uint32_t* bit_ofs, struct punderworks_command_TextResponse* msg, bool tao) {
    (void)buffer;
    (void)bit_ofs;
    (void)msg;
    (void)tao;

    canardEncodeScalar(buffer, *bit_ofs, 8, &msg->result);
    *bit_ofs += 8;
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wtype-limits"
    const uint8_t reply_len = msg->reply.len > 100 ? 100 : msg->reply.len;
#pragma GCC diagnostic pop
    if (!tao) {
        canardEncodeScalar(buffer, *bit_ofs, 7, &reply_len);
        *bit_ofs += 7;
    }
    for (size_t i=0; i < reply_len; i++) {
        canardEncodeScalar(buffer, *bit_ofs, 8, &msg->reply.data[i]);
        *bit_ofs += 8;
    }
}

/*
 decode punderworks_command_TextResponse, return true on failure, false on success
*/
bool __punderworks_command_TextResponse_decode(const CanardRxTransfer* transfer, uint32_t* bit_ofs, struct punderworks_command_TextResponse* msg, bool tao) {
    (void)transfer;
    (void)bit_ofs;
    (void)msg;
    (void)tao;
    canardDecodeScalar(transfer, *bit_ofs, 8, false, &msg->result);
    *bit_ofs += 8;

    if (!tao) {
        canardDecodeScalar(transfer, *bit_ofs, 7, false, &msg->reply.len);
        *bit_ofs += 7;
    } else {
        msg->reply.len = ((transfer->payload_len*8)-*bit_ofs)/8;
    }

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wtype-limits"
    if (msg->reply.len > 100) {
        return true; /* invalid value */
    }
#pragma GCC diagnostic pop
    for (size_t i=0; i < msg->reply.len; i++) {
        canardDecodeScalar(transfer, *bit_ofs, 8, false, &msg->reply.data[i]);
        *bit_ofs += 8;
    }

    return false; /* success */
}
#endif
#ifdef CANARD_DSDLC_TEST_BUILD
struct punderworks_command_TextResponse sample_punderworks_command_TextResponse_msg(void);
#endif
#ifdef __cplusplus
} // extern "C"

#ifdef DRONECAN_CXX_WRAPPERS
#include <canard/cxx_wrappers.h>
#endif
#endif
