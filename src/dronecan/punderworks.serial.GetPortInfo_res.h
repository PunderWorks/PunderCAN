#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <canard.h>


#define PUNDERWORKS_SERIAL_GETPORTINFO_RESPONSE_MAX_SIZE 41
#define PUNDERWORKS_SERIAL_GETPORTINFO_RESPONSE_SIGNATURE (0x9D0ABEB04D1E4DD4ULL)
#define PUNDERWORKS_SERIAL_GETPORTINFO_RESPONSE_ID 229

#define PUNDERWORKS_SERIAL_GETPORTINFO_RESPONSE_RESULT_OK 0
#define PUNDERWORKS_SERIAL_GETPORTINFO_RESPONSE_RESULT_NO_PORT 1
#define PUNDERWORKS_SERIAL_GETPORTINFO_RESPONSE_PROFILE_CUSTOM 0
#define PUNDERWORKS_SERIAL_GETPORTINFO_RESPONSE_PROFILE_ASTROPIXELS 1
#define PUNDERWORKS_SERIAL_GETPORTINFO_RESPONSE_PROFILE_PSI_PRO 2
#define PUNDERWORKS_SERIAL_GETPORTINFO_RESPONSE_PROFILE_MAESTRO 3
#define PUNDERWORKS_SERIAL_GETPORTINFO_RESPONSE_PROFILE_HCR 4

#if defined(__cplusplus) && defined(DRONECAN_CXX_WRAPPERS)
class punderworks_serial_GetPortInfo_cxx_iface;
#endif

struct punderworks_serial_GetPortInfoResponse {
#if defined(__cplusplus) && defined(DRONECAN_CXX_WRAPPERS)
    using cxx_iface = punderworks_serial_GetPortInfo_cxx_iface;
#endif
    uint8_t result;
    uint8_t profile;
    uint32_t baud;
    uint8_t format;
    uint8_t host;
    struct { uint8_t len; uint8_t data[32]; }label;
};

#ifdef __cplusplus
extern "C"
{
#endif

uint32_t _punderworks_serial_GetPortInfoResponse_encode(struct punderworks_serial_GetPortInfoResponse* msg, uint8_t* buffer
#if CANARD_ENABLE_TAO_OPTION
    , bool tao
#endif
);
bool _punderworks_serial_GetPortInfoResponse_decode(const CanardRxTransfer* transfer, struct punderworks_serial_GetPortInfoResponse* msg);

static inline uint32_t punderworks_serial_GetPortInfoResponse_encode(struct punderworks_serial_GetPortInfoResponse* msg, uint8_t* buffer
#if CANARD_ENABLE_TAO_OPTION
    , bool tao
#endif
) {

    return _punderworks_serial_GetPortInfoResponse_encode(msg, buffer
#if CANARD_ENABLE_TAO_OPTION
    , tao
#endif
    );

}

static inline bool punderworks_serial_GetPortInfoResponse_decode(const CanardRxTransfer* transfer, struct punderworks_serial_GetPortInfoResponse* msg) {

    return _punderworks_serial_GetPortInfoResponse_decode(transfer, msg);

}

#if defined(CANARD_DSDLC_INTERNAL)
static inline void __punderworks_serial_GetPortInfoResponse_encode(uint8_t* buffer, uint32_t* bit_ofs, struct punderworks_serial_GetPortInfoResponse* msg, bool tao);
static inline bool __punderworks_serial_GetPortInfoResponse_decode(const CanardRxTransfer* transfer, uint32_t* bit_ofs, struct punderworks_serial_GetPortInfoResponse* msg, bool tao);
void __punderworks_serial_GetPortInfoResponse_encode(uint8_t* buffer, uint32_t* bit_ofs, struct punderworks_serial_GetPortInfoResponse* msg, bool tao) {
    (void)buffer;
    (void)bit_ofs;
    (void)msg;
    (void)tao;

    canardEncodeScalar(buffer, *bit_ofs, 8, &msg->result);
    *bit_ofs += 8;
    canardEncodeScalar(buffer, *bit_ofs, 8, &msg->profile);
    *bit_ofs += 8;
    canardEncodeScalar(buffer, *bit_ofs, 32, &msg->baud);
    *bit_ofs += 32;
    canardEncodeScalar(buffer, *bit_ofs, 8, &msg->format);
    *bit_ofs += 8;
    canardEncodeScalar(buffer, *bit_ofs, 8, &msg->host);
    *bit_ofs += 8;
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wtype-limits"
    const uint8_t label_len = msg->label.len > 32 ? 32 : msg->label.len;
#pragma GCC diagnostic pop
    if (!tao) {
        canardEncodeScalar(buffer, *bit_ofs, 6, &label_len);
        *bit_ofs += 6;
    }
    for (size_t i=0; i < label_len; i++) {
        canardEncodeScalar(buffer, *bit_ofs, 8, &msg->label.data[i]);
        *bit_ofs += 8;
    }
}

/*
 decode punderworks_serial_GetPortInfoResponse, return true on failure, false on success
*/
bool __punderworks_serial_GetPortInfoResponse_decode(const CanardRxTransfer* transfer, uint32_t* bit_ofs, struct punderworks_serial_GetPortInfoResponse* msg, bool tao) {
    (void)transfer;
    (void)bit_ofs;
    (void)msg;
    (void)tao;
    canardDecodeScalar(transfer, *bit_ofs, 8, false, &msg->result);
    *bit_ofs += 8;

    canardDecodeScalar(transfer, *bit_ofs, 8, false, &msg->profile);
    *bit_ofs += 8;

    canardDecodeScalar(transfer, *bit_ofs, 32, false, &msg->baud);
    *bit_ofs += 32;

    canardDecodeScalar(transfer, *bit_ofs, 8, false, &msg->format);
    *bit_ofs += 8;

    canardDecodeScalar(transfer, *bit_ofs, 8, false, &msg->host);
    *bit_ofs += 8;

    if (!tao) {
        canardDecodeScalar(transfer, *bit_ofs, 6, false, &msg->label.len);
        *bit_ofs += 6;
    } else {
        msg->label.len = ((transfer->payload_len*8)-*bit_ofs)/8;
    }

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wtype-limits"
    if (msg->label.len > 32) {
        return true; /* invalid value */
    }
#pragma GCC diagnostic pop
    for (size_t i=0; i < msg->label.len; i++) {
        canardDecodeScalar(transfer, *bit_ofs, 8, false, &msg->label.data[i]);
        *bit_ofs += 8;
    }

    return false; /* success */
}
#endif
#ifdef CANARD_DSDLC_TEST_BUILD
struct punderworks_serial_GetPortInfoResponse sample_punderworks_serial_GetPortInfoResponse_msg(void);
#endif
#ifdef __cplusplus
} // extern "C"

#ifdef DRONECAN_CXX_WRAPPERS
#include <canard/cxx_wrappers.h>
#endif
#endif
