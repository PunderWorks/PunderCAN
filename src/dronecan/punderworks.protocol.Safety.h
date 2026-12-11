#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <canard.h>


#define PUNDERWORKS_PROTOCOL_SAFETY_MAX_SIZE 4
#define PUNDERWORKS_PROTOCOL_SAFETY_SIGNATURE (0xF720969DBB10C336ULL)
#define PUNDERWORKS_PROTOCOL_SAFETY_ID 20620

#define PUNDERWORKS_PROTOCOL_SAFETY_GROUP_DRIVE 1
#define PUNDERWORKS_PROTOCOL_SAFETY_GROUP_DOME 2
#define PUNDERWORKS_PROTOCOL_SAFETY_GROUP_BODY 4
#define PUNDERWORKS_PROTOCOL_SAFETY_GROUP_OTHER 8
#define PUNDERWORKS_PROTOCOL_SAFETY_GROUP_ALL 255
#define PUNDERWORKS_PROTOCOL_SAFETY_REASON_NONE 0
#define PUNDERWORKS_PROTOCOL_SAFETY_REASON_ESTOP 1
#define PUNDERWORKS_PROTOCOL_SAFETY_REASON_REMOTE_LOST 2
#define PUNDERWORKS_PROTOCOL_SAFETY_REASON_POWER 3
#define PUNDERWORKS_PROTOCOL_SAFETY_REASON_MOTORS_OFF 4
#define PUNDERWORKS_PROTOCOL_SAFETY_REASON_UPDATE 5

#if defined(__cplusplus) && defined(DRONECAN_CXX_WRAPPERS)
class punderworks_protocol_Safety_cxx_iface;
#endif

struct punderworks_protocol_Safety {
#if defined(__cplusplus) && defined(DRONECAN_CXX_WRAPPERS)
    using cxx_iface = punderworks_protocol_Safety_cxx_iface;
#endif
    uint8_t stopped;
    uint8_t reason;
    uint16_t timeout_ms;
};

#ifdef __cplusplus
extern "C"
{
#endif

uint32_t _punderworks_protocol_Safety_encode(struct punderworks_protocol_Safety* msg, uint8_t* buffer
#if CANARD_ENABLE_TAO_OPTION
    , bool tao
#endif
);
bool _punderworks_protocol_Safety_decode(const CanardRxTransfer* transfer, struct punderworks_protocol_Safety* msg);

static inline uint32_t punderworks_protocol_Safety_encode(struct punderworks_protocol_Safety* msg, uint8_t* buffer
#if CANARD_ENABLE_TAO_OPTION
    , bool tao
#endif
) {

    return _punderworks_protocol_Safety_encode(msg, buffer
#if CANARD_ENABLE_TAO_OPTION
    , tao
#endif
    );

}

static inline bool punderworks_protocol_Safety_decode(const CanardRxTransfer* transfer, struct punderworks_protocol_Safety* msg) {

    return _punderworks_protocol_Safety_decode(transfer, msg);

}

#if defined(CANARD_DSDLC_INTERNAL)
static inline void __punderworks_protocol_Safety_encode(uint8_t* buffer, uint32_t* bit_ofs, struct punderworks_protocol_Safety* msg, bool tao);
static inline bool __punderworks_protocol_Safety_decode(const CanardRxTransfer* transfer, uint32_t* bit_ofs, struct punderworks_protocol_Safety* msg, bool tao);
void __punderworks_protocol_Safety_encode(uint8_t* buffer, uint32_t* bit_ofs, struct punderworks_protocol_Safety* msg, bool tao) {
    (void)buffer;
    (void)bit_ofs;
    (void)msg;
    (void)tao;

    canardEncodeScalar(buffer, *bit_ofs, 8, &msg->stopped);
    *bit_ofs += 8;
    canardEncodeScalar(buffer, *bit_ofs, 8, &msg->reason);
    *bit_ofs += 8;
    canardEncodeScalar(buffer, *bit_ofs, 16, &msg->timeout_ms);
    *bit_ofs += 16;
}

/*
 decode punderworks_protocol_Safety, return true on failure, false on success
*/
bool __punderworks_protocol_Safety_decode(const CanardRxTransfer* transfer, uint32_t* bit_ofs, struct punderworks_protocol_Safety* msg, bool tao) {
    (void)transfer;
    (void)bit_ofs;
    (void)msg;
    (void)tao;
    canardDecodeScalar(transfer, *bit_ofs, 8, false, &msg->stopped);
    *bit_ofs += 8;

    canardDecodeScalar(transfer, *bit_ofs, 8, false, &msg->reason);
    *bit_ofs += 8;

    canardDecodeScalar(transfer, *bit_ofs, 16, false, &msg->timeout_ms);
    *bit_ofs += 16;

    return false; /* success */
}
#endif
#ifdef CANARD_DSDLC_TEST_BUILD
struct punderworks_protocol_Safety sample_punderworks_protocol_Safety_msg(void);
#endif
#ifdef __cplusplus
} // extern "C"

#ifdef DRONECAN_CXX_WRAPPERS
#include <canard/cxx_wrappers.h>
BROADCAST_MESSAGE_CXX_IFACE(punderworks_protocol_Safety, PUNDERWORKS_PROTOCOL_SAFETY_ID, PUNDERWORKS_PROTOCOL_SAFETY_SIGNATURE, PUNDERWORKS_PROTOCOL_SAFETY_MAX_SIZE);
#endif
#endif
