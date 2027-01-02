#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Tools/FoliagePaintReader.h"

#include <Base/Guid.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/UniquePtr.h>
#include <Foliage/FoliageAllocator.h>
#include <FoliageTools/Spawn/FoliageSpawnSource.h>

namespace rocks {

class FoliageTypeOpener;
class World;

// 절차 배치가 쓸 에셋을 편집기에서 읽는다(Docs/Design/Foliage 13.8절). 편집 창에서 고치고 저장하지
// 않은 값을 답한다. 메시와 액터 클래스는 저장된 것이다.
//
// 사용 예:
//   FoliageSpawnAssets assets(world, opener);
//   auto job = FoliageSpawnJob::Begin(world, assets, volumes, settings, scheduler);
//
// 수명: world와 opener를 빌린다. 읽은 메시를 이 객체가 붙잡는다. 스레드: World의 게임 스레드
// 전용이다.
class FoliageSpawnAssets final : public FoliageSpawnSource {
public:
    FoliageSpawnAssets(World& world, FoliageTypeOpener& opener) noexcept
        : world_(world), opener_(opener) {
    }

    FoliageSpawnAssets(const FoliageSpawnAssets&) = delete;
    FoliageSpawnAssets& operator=(const FoliageSpawnAssets&) = delete;

    Result<FoliageSpawnPlan>
    ReadSpawner(const SoftObjectRef<FoliageSpawner>& spawner,
                Array<SoftObjectRef<FoliageType>>& types) noexcept override;
    Result<FoliageSpawnTypeValues>
    ReadValues(const SoftObjectRef<FoliageType>& type) noexcept override;
    Result<FoliagePaintType> ReadPaint(const SoftObjectRef<FoliageType>& type) noexcept override;

private:
    World& world_;
    FoliageTypeOpener& opener_;
    HashMap<Guid, UniquePtr<FoliagePaintReader>> readers_{FoliageAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
