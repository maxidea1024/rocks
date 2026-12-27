// 쿠킹한 레벨에서 지형 충돌 읽기(Docs/Design/Terrain 9.7.4절).
#include <Terrain/Components/TerrainCollisionComponent.generated.h>
#include <Terrain/Components/TerrainCollisionComponent.h>
#include <Terrain/Components/TerrainCookedCollisionData.h>
#include <Terrain/TerrainAllocator.h>

#include <Core/Error.h>
#include <Core/Move.h>
#include <Object/CookedLevelData.h>

namespace rocks {

Result<void> TerrainCollisionComponent::ReadCookedLevelData(CookedLevelDataReader& in) noexcept {
    auto read = TerrainCookedCollisionData::TryRead(in.Bytes());
    if (!read) {
        ResetCollisionData();
        return Result<void>::Failure(read.Error());
    }

    TerrainCookedCollisionData& cooked = read.Value();
    auto made = UniquePtr<TerrainCollisionData>::TryMake(TerrainAllocator(), Move(cooked.values));
    if (!made) {
        ResetCollisionData();
        return Result<void>::Failure(made.Error());
    }

    data_ = Move(made.Value());
    shapes_ = TerrainCollisionShapes{};
    cookedComplexShape_ = Move(cooked.complexShape);
    cookedSimpleShape_ = Move(cooked.simpleShape);
    InvalidateBounds();
    if (IsRegistered()) {
        RecreatePhysics();
        UpdateOverlaps();
        NotifyNavigationDataChanged();
    }

    return Result<void>::Success();
}

} // namespace rocks
