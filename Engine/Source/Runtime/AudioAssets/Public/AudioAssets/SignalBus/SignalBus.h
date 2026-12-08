#pragma once

#include <AssetRuntime/Package.h>
#include <AudioAssets/SignalBus/SignalBusData.h>
#include <Meta/Annotations.h>
#include <Object/ObjectAccessContext.h>

// 신호 버스다(Docs/Design/AudioSystem 3.54.2절, UE UAudioBus — AudioBus.h:13–21·94–95). 재생의
// 신호를 세 지점에서 받아 SignalBusSound로 다시 재생하거나 envelope follower가 읽는 "신호 줄"이다
// (MixBus는 submix 대응).
//
// 스레드: 에셋 객체 Registry의 소유 스레드(게임 스레드) 전용이다.
namespace rocks {

class ObjectRegistry;

// 채널 수다(UE EAudioBusChannels — 1·2·4·6·8).
ROCKS_ENUM()
enum class SignalBusChannels : uint8 {
    Mono = 0,
    Stereo = 1,
    Quad = 2,
    FivePointOne = 3,
    SevenPointOne = 4
};

ROCKS_AUDIOASSETS_API uint32 SignalBusChannelCount(SignalBusChannels channels) noexcept;

ROCKS_CLASS()
class ROCKS_AUDIOASSETS_API SignalBus final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit SignalBus(Allocator& allocator) noexcept {
        (void)allocator;
    }

    ROCKS_PROPERTY(Edit, Category = "Signal Bus")
    SignalBusChannels channels = SignalBusChannels::Mono;

    // 스냅숏이다(키 = 이 객체의 AudioObjectKey). allocator는 스레드 안전하고 엔진보다 오래 살아야
    // 한다. 오류: 채널 범위 밖 InvalidArgument, 할당 실패.
    Result<SignalBusRef> MakeRef(Allocator& allocator, ObjectRegistry& registry,
                                 const ObjectAccessContext& access) const noexcept;

    // 가리키는 값(키·채널)이다.
    SignalBusTarget Target() const noexcept;
};

} // namespace rocks
