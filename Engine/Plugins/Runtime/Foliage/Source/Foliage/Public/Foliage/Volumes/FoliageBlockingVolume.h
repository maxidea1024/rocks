#pragma once

#include <Base/Compiler.h>
#include <Curves/TangentCurve.h>
#include <Foliage/Volumes/FoliageVolumeBox.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <Object/SubobjectDefaultsContext.h>
#include <World/SoftEntityId.h>
#include <World/Volume.h>

namespace rocks {

// 식생 볼륨(FoliageVolume)이 이 안에는 심지 않게 한다(UE AProceduralFoliageBlockingVolume,
// Docs/Design/Foliage 13.5절). 길이나 집터를 비운다. 손으로 칠하는 것은 막지 않는다. 편집기
// 전용이다.
//
// 사용 예:
//   auto blocker = world.SpawnActor<FoliageBlockingVolume>(SpawnParams::At(road, level));
//   // targetVolume이 비었으므로 모든 볼륨을 막는다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(EditorOnly, DisplayName = "Procedural Foliage Blocking Volume")
class ROCKS_FOLIAGE_API FoliageBlockingVolume : public Volume {
    ROCKS_GENERATED_BODY()

public:
    explicit FoliageBlockingVolume(Allocator& allocator) noexcept;

    // 상자다. 놓인 볼륨에는 늘 있다.
    ObjectHandle BoxHandle() const noexcept {
        return box_.Handle();
    }

    // 선언 root의 기본값을 정한다. 오류: 할당 실패.
    static Result<void> InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;

#if ROCKS_WITH_EDITOR_DATA
    // FoliageWorldSubsystem::BlockingVolumes에 넣고 뺀다. 편집 World에서도 부른다.
    void OnFrameworkComponentsRegistered() noexcept override;
    void OnFrameworkComponentsUnregistering() noexcept override;
#endif

protected:
    ROCKS_PROPERTY(Subobject, Root, Name = "box") ObjectRef<FoliageVolumeBox> box_;

public:
    // 이 Actor의 Level을 기준으로 푼다(World::Resolve). 찾지 못하면 아무것도 막지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Procedural Foliage", AllowedTypes = "rocks::FoliageVolume",
                   Help = "Procedural foliage volume to block. Empty blocks every volume.")
    SoftEntityId targetVolume;
    ROCKS_PROPERTY(Edit, Category = "Procedural Foliage|Falloff",
                   Help = "Whether some plants may grow near the border of this volume.")
    bool useFalloffCurve = false;
    // 가로는 가운데에서의 거리(0–1), 세로는 심을 확률이다.
    ROCKS_PROPERTY(Edit, Category = "Procedural Foliage|Falloff", EnableIf = "useFalloffCurve",
                   Help = "Chance to keep an instance over its distance from the center of this "
                          "volume. 0 to 1 on both axes.")
    TangentCurve falloffCurve;
};

} // namespace rocks
