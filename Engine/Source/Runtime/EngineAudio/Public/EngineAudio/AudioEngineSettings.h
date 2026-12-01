#pragma once

#include <Core/Result.h>

// `audio.*` CVar 등록이다(Docs/Design/AudioSystem 3.35.10절). 모듈 RegisterSettings가 부르고,
// 호스트 없이 설정 문맥을 만드는 시험도 부른다.
namespace rocks {

namespace config {
class ConfigContext;
} // namespace config

// 오류는 ConfigContext::Register와 같다. 두 번 불러도 된다(같은 핸들 등록은 멱등).
ROCKS_ENGINEAUDIO_API Result<void>
RegisterEngineAudioSettings(config::ConfigContext& context) noexcept;

// 실효 voice 상한이다(3.50.9절 AU9c — UE FAudioDevice::GetMaxChannels와 같다): count가 0보다 크면
// count, 아니면 maxVoices에 scale([0, 1]로 자름)을 곱해 버린 값을 [1, maxVoices]로 자른다.
ROCKS_ENGINEAUDIO_API uint32 ComputeEffectiveVoiceLimit(uint32 maxVoices, int32 count,
                                                        float scale) noexcept;

} // namespace rocks
