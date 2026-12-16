#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <canard.h>


#define PUNDERWORKS_CAPI_EXCHANGE_RESPONSE_MAX_SIZE 181
#define PUNDERWORKS_CAPI_EXCHANGE_RESPONSE_SIGNATURE (0x9E325B64DB7F950ULL)
#define PUNDERWORKS_CAPI_EXCHANGE_RESPONSE_ID 243

#if defined(__cplusplus) && defined(DRONECAN_CXX_WRAPPERS)
class punderworks_capi_Exchange_cxx_iface;
#endif

struct punderworks_capi_ExchangeResponse {
#if defined(__cplusplus) && defined(DRONECAN_CXX_WRAPPERS)
    using cxx_iface = punderworks_capi_Exchange_cxx_iface;
#endif
    bool more;
    struct { uint8_t len; uint8_t data[179]; }line;
};

#ifdef __cplusplus
extern "C"
{
#endif

uint32_t _punderworks_capi_ExchangeResponse_encode(struct punderworks_capi_ExchangeResponse* msg, uint8_t* buffer
#if CANARD_ENABLE_TAO_OPTION
    , bool tao
#endif
);
bool _punderworks_capi_ExchangeResponse_decode(const CanardRxTransfer* transfer, struct punderworks_capi_ExchangeResponse* msg);

static inline uint32_t punderworks_capi_ExchangeResponse_encode(struct punderworks_capi_ExchangeResponse* msg, uint8_t* buffer
#if CANARD_ENABLE_TAO_OPTION
    , bool tao
#endif
) {

    return _punderworks_capi_ExchangeResponse_encode(msg, buffer
#if CANARD_ENABLE_TAO_OPTION
    , tao
#endif
    );

}

static inline bool punderworks_capi_ExchangeResponse_decode(const CanardRxTransfer* transfer, struct punderworks_capi_ExchangeResponse* msg) {

    return _punderworks_capi_ExchangeResponse_decode(transfer, msg);

}

#if defined(CANARD_DSDLC_INTERNAL)
static inline void __punderworks_capi_ExchangeResponse_encode(uint8_t* buffer, uint32_t* bit_ofs, struct punderworks_capi_ExchangeResponse* msg, bool tao);
static inline bool __punderworks_capi_ExchangeResponse_decode(const CanardRxTransfer* transfer, uint32_t* bit_ofs, struct punderworks_capi_ExchangeResponse* msg, bool tao);
void __punderworks_capi_ExchangeResponse_encode(uint8_t* buffer, uint32_t* bit_ofs, struct punderworks_capi_ExchangeResponse* msg, bool tao) {
    (void)buffer;
    (void)bit_ofs;
    (void)msg;
    (void)tao;

    canardEncodeScalar(buffer, *bit_ofs, 1, &msg->more);
    *bit_ofs += 1;
    *bit_ofs += 7;
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wtype-limits"
    const uint8_t line_len = msg->line.len > 179 ? 179 : msg->line.len;
#pragma GCC diagnostic pop
    if (!tao) {
        canardEncodeScalar(buffer, *bit_ofs, 8, &line_len);
        *bit_ofs += 8;
    }
    for (size_t i=0; i < line_len; i++) {
        canardEncodeScalar(buffer, *bit_ofs, 8, &msg->line.data[i]);
        *bit_ofs += 8;
    }
}

/*
 decode punderworks_capi_ExchangeResponse, return true on failure, false on success
*/
bool __punderworks_capi_ExchangeResponse_decode(const CanardRxTransfer* transfer, uint32_t* bit_ofs, struct punderworks_capi_ExchangeResponse* msg, bool tao) {
    (void)transfer;
    (void)bit_ofs;
    (void)msg;
    (void)tao;
    canardDecodeScalar(transfer, *bit_ofs, 1, false, &msg->more);
    *bit_ofs += 1;

    *bit_ofs += 7;

    if (!tao) {
        canardDecodeScalar(transfer, *bit_ofs, 8, false, &msg->line.len);
        *bit_ofs += 8;
    } else {
        msg->line.len = ((transfer->payload_len*8)-*bit_ofs)/8;
    }

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wtype-limits"
    if (msg->line.len > 179) {
        return true; /* invalid value */
    }
#pragma GCC diagnostic pop
    for (size_t i=0; i < msg->line.len; i++) {
        canardDecodeScalar(transfer, *bit_ofs, 8, false, &msg->line.data[i]);
        *bit_ofs += 8;
    }

    return false; /* success */
}
#endif
#ifdef CANARD_DSDLC_TEST_BUILD
struct punderworks_capi_ExchangeResponse sample_punderworks_capi_ExchangeResponse_msg(void);
#endif
#ifdef __cplusplus
} // extern "C"

#ifdef DRONECAN_CXX_WRAPPERS
#include <canard/cxx_wrappers.h>
#endif
#endif
