#pragma once

#include <EngineAudio/ReverbZoneComponent.h>
#include <Meta/Annotations.h>
#include <Object/SubobjectDefaultsContext.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Volume.h>

namespace rocks {

// 안에 들어가면 리버브와 버스 효과가 바뀌는 영역이다(Docs/Design/AudioSystem 3.63.13절, UE
// AAudioVolume). 선언 root인 상자가 영역의 모양이고, 거기 붙은 ReverbZoneComponent가 값을 갖는다.
// 상자는 충돌이 없고 내비게이션에 영향을 주지 않는다.
//
// 사용 예(코드로 놓기):
//   auto volume = world.SpawnActor<AudioVolume>(SpawnParams::At(transform));
//   world.With<AudioVolume>(volume.Value(), [&](AudioVolume& cave) noexcept {
//       return world.With<ReverbZoneComponent>(
//           cave.ZoneHandle(), [&](ReverbZoneComponent& zone) noexcept {
//               return zone.SetPresetAsset(cavePreset);
//           });
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(Help = "A region with its own reverb, ambient zone settings and bus effects.")
class ROCKS_ENGINEAUDIO_API AudioVolume : public Volume {
    ROCKS_GENERATED_BODY()

public:
    // 상자의 기본 반 크기(cm)다(UE 볼륨의 기본 크기).
    static constexpr double DefaultVolumeHalfExtent = 100.0;

    explicit AudioVolume(Allocator& allocator) noexcept : Volume(allocator) {
    }

    // 선언 root 상자다(SpawnActor부터 있다. 파괴되면 null).
    ObjectHandle BoundsHandle() const noexcept {
        return bounds.Handle();
    }

    // 상자에 붙은 리버브 영역이다.
    ObjectHandle ZoneHandle() const noexcept {
        return zone.Handle();
    }

    // 선언 컴포넌트의 기본값을 정한다(Docs/Design/Prefab 10.2절 — SpawnActor와 로드가 부른다).
    static Result<void> InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;

protected:
    ROCKS_PROPERTY(Subobject, Root) ObjectRef<BoxComponent> bounds;
    ROCKS_PROPERTY(Subobject, AttachParent = "bounds")
    ObjectRef<ReverbZoneComponent> zone;
};

} // namespace rocks
