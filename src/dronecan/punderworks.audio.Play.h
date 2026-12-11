#pragma once
#include <punderworks.audio.Play_req.h>
#include <punderworks.audio.Play_res.h>

#define PUNDERWORKS_AUDIO_PLAY_ID 238
#define PUNDERWORKS_AUDIO_PLAY_SIGNATURE (0xB06E55E88BB7A66AULL)

#if defined(__cplusplus) && defined(DRONECAN_CXX_WRAPPERS)
#include <canard/cxx_wrappers.h>
SERVICE_MESSAGE_CXX_IFACE(punderworks_audio_Play, PUNDERWORKS_AUDIO_PLAY_ID, PUNDERWORKS_AUDIO_PLAY_SIGNATURE, PUNDERWORKS_AUDIO_PLAY_REQUEST_MAX_SIZE, PUNDERWORKS_AUDIO_PLAY_RESPONSE_MAX_SIZE);
#endif
