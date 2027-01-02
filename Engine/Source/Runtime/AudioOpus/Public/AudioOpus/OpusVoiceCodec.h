#pragma once

#include <VoiceChat/VoiceCodec.h>

// 음성 채팅의 Opus 인코더와 디코더다(Docs/Design/AudioSystem 3.69.2절). 48 kHz mono 20 ms, VOIP,
// VBR, 복잡도 5, FEC(예상 손실 10%)로 정해져 있다. 모듈이 시작할 때 VoiceCodecRegistry에 넣으므로
// 게임은 등록부로 만들고, 아래 함수는 시험과 도구가 직접 쓴다.
namespace rocks::audio {

// 오류: bitsPerSecond 범위 밖 InvalidArgument, 할당 실패 OutOfMemory, libopus 오류 Unsupported.
ROCKS_AUDIOOPUS_API Result<UniquePtr<voicechat::VoiceEncoder>>
CreateOpusVoiceEncoder(Allocator& allocator, uint32 bitsPerSecond) noexcept;

// 오류: 할당 실패 OutOfMemory, libopus 오류 Unsupported. 디코더는 만든 뒤 할당하지 않는다.
ROCKS_AUDIOOPUS_API Result<UniquePtr<voicechat::VoiceDecoder>>
CreateOpusVoiceDecoder(Allocator& allocator) noexcept;

} // namespace rocks::audio
