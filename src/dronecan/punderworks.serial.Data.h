#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <canard.h>


#define PUNDERWORKS_SERIAL_DATA_MAX_SIZE 68
#define PUNDERWORKS_SERIAL_DATA_SIGNATURE (0x153BB66E14A5A226ULL)
#define PUNDERWORKS_SERIAL_DATA_ID 20640

#if defined(__cplusplus) && defined(DRONECAN_CXX_WRAPPERS)
class punderworks_serial_Data_cxx_iface;
#endif

struct punderworks_serial_Data {
#if defined(__cplusplus) && defined(DRONECAN_CXX_WRAPPERS)
    using cxx_iface = punderworks_serial_Data_cxx_iface;
#endif
    uint8_t peer;
    uint8_t port;
    uint8_t seq;
    struct { uint8_t len; uint8_t data[64]; }data;
};

#ifdef __cplusplus
extern "C"
{
#endif

uint32_t _punderworks_serial_Data_encode(struct punderworks_serial_Data* msg, uint8_t* buffer
#if CANARD_ENABLE_TAO_OPTION
    , bool tao
#endif
);
bool _punderworks_serial_Data_decode(const CanardRxTransfer* transfer, struct punderworks_serial_Data* msg);

static inline uint32_t punderworks_serial_Data_encode(struct punderworks_serial_Data* msg, uint8_t* buffer
#if CANARD_ENABLE_TAO_OPTION
    , bool tao
#endif
) {

    return _punderworks_serial_Data_encode(msg, buffer
#if CANARD_ENABLE_TAO_OPTION
    , tao
#endif
    );

}

static inline bool punderworks_serial_Data_decode(const CanardRxTransfer* transfer, struct punderworks_serial_Data* msg) {

    return _punderworks_serial_Data_decode(transfer, msg);

}

#if defined(CANARD_DSDLC_INTERNAL)
static inline void __punderworks_serial_Data_encode(uint8_t* buffer, uint32_t* bit_ofs, struct punderworks_serial_Data* msg, bool tao);
static inline bool __punderworks_serial_Data_decode(const CanardRxTransfer* transfer, uint32_t* bit_ofs, struct punderworks_serial_Data* msg, bool tao);
void __punderworks_serial_Data_encode(uint8_t* buffer, uint32_t* bit_ofs, struct punderworks_serial_Data* msg, bool tao) {
    (void)buffer;
    (void)bit_ofs;
    (void)msg;
    (void)tao;

    canardEncodeScalar(buffer, *bit_ofs, 8, &msg->peer);
    *bit_ofs += 8;
    canardEncodeScalar(buffer, *bit_ofs, 8, &msg->port);
    *bit_ofs += 8;
    canardEncodeScalar(buffer, *bit_ofs, 8, &msg->seq);
    *bit_ofs += 8;
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wtype-limits"
    const uint8_t data_len = msg->data.len > 64 ? 64 : msg->data.len;
#pragma GCC diagnostic pop
    if (!tao) {
        canardEncodeScalar(buffer, *bit_ofs, 7, &data_len);
        *bit_ofs += 7;
    }
    for (size_t i=0; i < data_len; i++) {
        canardEncodeScalar(buffer, *bit_ofs, 8, &msg->data.data[i]);
        *bit_ofs += 8;
    }
}

/*
 decode punderworks_serial_Data, return true on failure, false on success
*/
bool __punderworks_serial_Data_decode(const CanardRxTransfer* transfer, uint32_t* bit_ofs, struct punderworks_serial_Data* msg, bool tao) {
    (void)transfer;
    (void)bit_ofs;
    (void)msg;
    (void)tao;
    canardDecodeScalar(transfer, *bit_ofs, 8, false, &msg->peer);
    *bit_ofs += 8;

    canardDecodeScalar(transfer, *bit_ofs, 8, false, &msg->port);
    *bit_ofs += 8;

    canardDecodeScalar(transfer, *bit_ofs, 8, false, &msg->seq);
    *bit_ofs += 8;

    if (!tao) {
        canardDecodeScalar(transfer, *bit_ofs, 7, false, &msg->data.len);
        *bit_ofs += 7;
    } else {
        msg->data.len = ((transfer->payload_len*8)-*bit_ofs)/8;
    }

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wtype-limits"
    if (msg->data.len > 64) {
        return true; /* invalid value */
    }
#pragma GCC diagnostic pop
    for (size_t i=0; i < msg->data.len; i++) {
        canardDecodeScalar(transfer, *bit_ofs, 8, false, &msg->data.data[i]);
        *bit_ofs += 8;
    }

    return false; /* success */
}
#endif
#ifdef CANARD_DSDLC_TEST_BUILD
struct punderworks_serial_Data sample_punderworks_serial_Data_msg(void);
#endif
#ifdef __cplusplus
} // extern "C"

#ifdef DRONECAN_CXX_WRAPPERS
#include <canard/cxx_wrappers.h>
BROADCAST_MESSAGE_CXX_IFACE(punderworks_serial_Data, PUNDERWORKS_SERIAL_DATA_ID, PUNDERWORKS_SERIAL_DATA_SIGNATURE, PUNDERWORKS_SERIAL_DATA_MAX_SIZE);
#endif
#endif
