#pragma once

#include <AssetRuntime/Package.h>
#include <Audio/AudioSpatializer.h>
#include <Core/Memory/SharedPtr.h>

// 공간화 plugin 원천 설정 에셋 기반이다(Docs/Design/AudioSystem 3.55.2·3.55.5절, UE
// USpatializationPluginSourceSettingsBase). plugin 모듈이 하위 형식을 정의하고, 감쇠 설정
// (AttenuationSettings::pluginSettings)이 가리킨다. 재생은 MakeSettings가 만든 불변 스냅숏을 쓰고,
// plugin은 AudioSpatializerSettings::TypeKey로 제 형식인지 확인한 뒤 읽는다.
//
// 스레드: 에셋 객체 Registry의 소유 스레드(게임 스레드) 전용이다.
//
// 사용 예(plugin 모듈):
//   class MyHrtfSettings final : public SpatializerSourceSettings {
//       Result<SharedPtr<const audio::AudioSpatializerSettings>>
//       MakeSettings(Allocator& allocator) const noexcept override { ... }
//   };
namespace rocks {

ROCKS_CLASS(Abstract)
class ROCKS_AUDIOASSETS_API SpatializerSourceSettings : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit SpatializerSourceSettings(Allocator& allocator) noexcept {
        (void)allocator;
    }

    // 불변 설정 스냅숏을 allocator로 만든다(allocator는 스레드 안전해야 한다 — 제어 pipe가 마지막
    // 참조를 놓는다). 오류: 범위 밖 값 InvalidArgument, 할당 실패 OutOfMemory.
    virtual Result<SharedPtr<const audio::AudioSpatializerSettings>>
    MakeSettings(Allocator& allocator) const noexcept = 0;
};

} // namespace rocks
