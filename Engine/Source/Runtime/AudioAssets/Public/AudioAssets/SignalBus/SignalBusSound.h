#pragma once

#include <AudioAssets/SignalBus/SignalBus.h>
#include <AudioAssets/SoundSource.h>
#include <Object/ObjectRefs.h>

// 신호 버스 사운드다(Docs/Design/AudioSystem 3.54.2절, UE USoundSourceBus —
// SoundSourceBus.h:24–46). 신호 버스를 재생 원본으로 재생한다(볼륨·감쇠·분류·출력
// 버스·send·모듈레이션은 SoundSource 그대로, pitch는 쓰지 않는다). signalBus가 없으면 이 객체 키로
// 만든 자동 버스(채널 = busChannels)다.
namespace rocks {

// 재생 채널이다(UE ESourceBusChannels — Mono·Stereo).
ROCKS_ENUM()
enum class SignalBusSoundChannels : uint8 {
    Mono = 0,
    Stereo = 1
};

ROCKS_CLASS()
class ROCKS_AUDIOASSETS_API SignalBusSound final : public SoundSource {
    ROCKS_GENERATED_BODY()

public:
    explicit SignalBusSound(Allocator& allocator) noexcept : SoundSource(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Sound|Signal Bus", DisplayName = "Signal Bus Channels")
    SignalBusSoundChannels busChannels = SignalBusSoundChannels::Mono;
    // 초(0 = 무한 loop, 아니면 one-shot — UE SourceBusDuration)다.
    ROCKS_PROPERTY(Edit, Category = "Sound|Signal Bus", DisplayName = "Signal Bus Duration",
                   Min = 0, Units = "Seconds",
                   Help = "Play length of the signal bus sound. Zero loops until stopped.")
    float duration = 0.0f;
    // 읽을 신호 버스(UE AudioBus — null이면 자동 버스)다.
    ROCKS_PROPERTY(Edit, Category = "Sound|Signal Bus", DisplayName = "Signal Bus Return")
    ObjectRef<SignalBus> signalBus;

    // 이 사운드가 읽는 버스(send 대상 해석에도 쓴다)다. registry·access는 이 객체의 Registry와
    // 소유 문맥이다. 오류: signalBus를 찾지 못함 InvalidArgument.
    Result<SignalBusTarget> ReadTarget(ObjectRegistry& registry,
                                       const ObjectAccessContext& access) const noexcept;

protected:
    Result<void> FillPlayable(SoundPlayable& playable) const noexcept override;
    Result<void> FillPlayableReferences(SoundPlayable& playable, Allocator& allocator,
                                        ObjectRegistry& registry,
                                        const ObjectAccessContext& access) const noexcept override;
};

} // namespace rocks
