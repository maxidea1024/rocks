#pragma once

#include <Base/Compiler.h>
#include <Foliage/FoliageSpawner.h>
#include <Foliage/Volumes/FoliageVolumeBox.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <Object/SoftObjectRef.h>
#include <Object/SubobjectDefaultsContext.h>
#include <World/Volume.h>

namespace rocks {

// 안쪽의 땅에 숲을 심는 볼륨이다(UE AProceduralFoliageVolume, Docs/Design/Foliage 13.5절). 무엇이
// 어떻게 자라는지는 spawner가 정한다. 심은 식생은 칸(FoliageCellActor)에 있고, 이 볼륨을 기억해
// 다시 뿌릴 때 그것만 바뀐다.
//
// 편집기 전용이다: 쿠킹한 레벨에는 식생만 있고 볼륨은 없다.
//
// 사용 예(레벨에 놓고 숲을 정한다):
//   auto volume = world.SpawnActor<FoliageVolume>(SpawnParams::At(place, level));
//   auto set = world.With<FoliageVolume>(volume.Value(), [&](FoliageVolume& value) noexcept {
//       return value.spawner.TryAssign(forest, StringView());
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(EditorOnly, DisplayName = "Procedural Foliage Volume")
class ROCKS_FOLIAGE_API FoliageVolume : public Volume {
    ROCKS_GENERATED_BODY()

public:
    explicit FoliageVolume(Allocator& allocator) noexcept;

    // 상자다. 놓인 볼륨에는 늘 있다.
    ObjectHandle BoxHandle() const noexcept {
        return box_.Handle();
    }

    // 선언 root의 기본값을 정한다. 오류: 할당 실패.
    static Result<void> InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;

#if ROCKS_WITH_EDITOR_DATA
    // FoliageWorldSubsystem::Volumes에 넣고 뺀다. 편집 World에서도 부른다.
    void OnFrameworkComponentsRegistered() noexcept override;
    void OnFrameworkComponentsUnregistering() noexcept override;
#endif

protected:
    ROCKS_PROPERTY(Subobject, Root, Name = "box") ObjectRef<FoliageVolumeBox> box_;

public:
    ROCKS_PROPERTY(Edit, Category = "Procedural Foliage",
                   Help = "Procedural foliage spawner that decides what grows in this volume.")
    SoftObjectRef<FoliageSpawner> spawner;
    ROCKS_PROPERTY(Edit, Category = "Procedural Foliage", Help = "Whether plants grow on terrain.")
    bool allowTerrain = true;
    ROCKS_PROPERTY(Edit, Category = "Procedural Foliage",
                   Help = "Whether plants grow on static meshes.")
    bool allowStaticMesh = true;
    ROCKS_PROPERTY(Edit, Category = "Procedural Foliage",
                   Help = "Whether plants grow on translucent surfaces.")
    bool allowTranslucent = false;
    ROCKS_PROPERTY(Edit, Category = "Procedural Foliage",
                   Help = "Whether plants grow on other foliage.")
    bool allowFoliage = false;
    ROCKS_PROPERTY(Edit, Category = "Procedural Foliage",
                   Help = "Whether to draw the borders of the simulated tiles.")
    bool showDebugTiles = false;
};

} // namespace rocks
