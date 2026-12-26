#pragma once

#include <AbilityCues/CueRuntimeElement.h>
#include <AbilityCues/CueStrength.h>
#include <Core/Memory/Allocator.h>
#include <EngineAudio/SoundAttachOptions.h>
#include <Object/AssetId.h>

namespace rocks {

class AudioWorldSubsystem;
class SoundSourceRef;

namespace detail {

// SoundCueElement의 실행 객체다.
class SoundCueRuntime final : public CueRuntimeElement {
public:
    // allocator는 재생 스냅숏이 쓴다. 오디오 스레드에서 놓을 수 있어야 하고 모든 재생보다 오래
    // 산다.
    SoundCueRuntime(AssetId sound, const CueStrength& volume, const CueStrength& pitch,
                    double fadeOutSeconds, Allocator& allocator) noexcept
        : sound_(sound), volume_(volume), pitch_(pitch), fadeOutSeconds_(fadeOutSeconds),
          allocator_(&allocator) {
    }

    // 소리를 내지 않는 실행이면 아무것도 하지 않고 성공이다. 오류: 소리를 읽지 못했으면 NotFound,
    // 되풀이하는 소리가 한 번짜리 목록에 있으면 InvalidArgument, 재생을 시작하지 못함.
    Result<void> Play(CuePlayContext& context) const noexcept override;

private:
    Result<void> PlayAtPlace(CuePlayContext& context, AudioWorldSubsystem& audio,
                             const SoundSourceRef& sound, float volume, float pitch) const noexcept;
    Result<void> PlayAttached(CuePlayContext& context, AudioWorldSubsystem& audio,
                              const SoundSourceRef& sound, float volume,
                              float pitch) const noexcept;

    AssetId sound_;
    CueStrength volume_;
    CueStrength pitch_;
    double fadeOutSeconds_;
    Allocator* allocator_;
};

} // namespace detail
} // namespace rocks
