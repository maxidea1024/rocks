#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

// 음성 채팅 묶음의 형식이다(Docs/Design/AudioSystem 3.69.3절). 묶음 하나는 20 ms이고 머리 3 byte
// 뒤에 codec 자료가 온다. 서버는 전달할 때 ParseVoicePacket만 쓰고 내용을 열지 않는다. 누가
// 말했는지는 묶음에 없다 — 서버가 보낸 연결에서 알아내 붙인다.
//
// 사용 예(받은 묶음 검사):
//   auto packet = ParseVoicePacket(bytes);
//   if (!packet) { return; }   // CorruptData — 길이나 판이 다르다
//   const VoicePacketHeader& header = packet.Value().header;
namespace rocks::voicechat {

// 음성 PCM의 형식이다: 48 kHz mono, 묶음 하나에 960 frame.
inline constexpr uint32 VoiceSampleRate = 48000;
inline constexpr uint32 VoiceFrameSamples = 960;
inline constexpr uint32 VoiceFrameMilliseconds = 20;

inline constexpr uint32 VoicePacketHeaderBytes = 3;
inline constexpr uint32 MaxVoicePacketBytes = 256;
inline constexpr uint32 MaxVoicePayloadBytes = MaxVoicePacketBytes - VoicePacketHeaderBytes;
inline constexpr uint8 VoicePacketVersion = 0;
// 말 번호는 이 값에서 0으로 돈다.
inline constexpr uint8 VoiceTalkNumberCount = 32;

struct VoicePacketHeader {
    // 20 ms 칸 번호다. 말이 없는 동안에도 오르는 시각이고 16비트에서 돈다.
    uint16 frame = 0;
    // 말(쉬지 않고 이어진 소리)의 번호다. [0, VoiceTalkNumberCount).
    uint8 talk = 0;
    // 말의 마지막 묶음이다.
    bool last = false;
};

struct VoicePacketView {
    VoicePacketHeader header;
    // 1–MaxVoicePayloadBytes byte다. 넘긴 bytes를 가리킨다.
    Span<const uint8> payload;
};

// bytes를 나눈다. 길이가 [4, MaxVoicePacketBytes] 밖이거나 판이 다르면 CorruptData다.
ROCKS_VOICECHAT_API Result<VoicePacketView> ParseVoicePacket(Span<const uint8> bytes) noexcept;

// header를 out의 앞 VoicePacketHeaderBytes에 쓴다. out은 그 이상이고 talk는 범위 안이어야 한다.
ROCKS_VOICECHAT_API void WriteVoicePacketHeader(const VoicePacketHeader& header,
                                                Span<uint8> out) noexcept;

} // namespace rocks::voicechat
