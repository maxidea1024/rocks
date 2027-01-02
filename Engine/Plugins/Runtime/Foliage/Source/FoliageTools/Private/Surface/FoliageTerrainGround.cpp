#include "FoliageTerrainGround.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliageNormalSpread.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <FoliageTools/Surface/FoliageNormalSampling.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <World/World.h>

namespace rocks {

namespace {

// 월드에서 지형 공간으로 다녀오며 생기는 오차다(정점 단위). 바깥 테두리의 자리를 안으로 들인다.
constexpr double FoliageTerrainBorder = 1.0e-3;
// 구멍인지 볼 때 땅의 위아래로 보는 길이(cm)다.
constexpr double FoliageHoleReach = 1.0;

// 지형은 이보다 훨씬 작다. 정수로 바꿀 수 없는 먼 자리를 여기서 자른다.
constexpr double FoliageFarthestKey = 1.0e9;

int32 FoliageTerrainKey(double value, int32 quads) noexcept {
    const double key = math::Floor(value / static_cast<double>(quads));
    return static_cast<int32>(math::Clamp(key, -FoliageFarthestKey, FoliageFarthestKey));
}

} // namespace

Optional<FoliageTerrainGround> FoliageTerrainGround::Find(World& world,
                                                          const Guid& terrain) noexcept {
    auto* const terrains = world.GetSubsystem<TerrainWorldSubsystem>();
    const TerrainInfo* const info = terrains != nullptr ? terrains->FindInfo(terrain) : nullptr;
    if (info == nullptr || info->ComponentSizeQuads() <= 0) {
        return {};
    }

    const Optional<Transform> place = terrains->TerrainToWorld(terrain);
    if (!place || !place->TryInverseTransformPoint(Vec3d::Zero())) {
        return {};
    }

    return FoliageTerrainGround(*terrains, *info, *place);
}

Optional<Vec3d> FoliageTerrainGround::LocalOf(const Vec3d& position) const noexcept {
    auto local = place_.TryInverseTransformPoint(position);
    return local ? Optional<Vec3d>(local.Value()) : Optional<Vec3d>();
}

int32 FoliageTerrainGround::ComponentQuads() const noexcept {
    return info_->ComponentSizeQuads();
}

IntVec2 FoliageTerrainGround::KeyAt(const Vec3d& local) const noexcept {
    const int32 quads = ComponentQuads();
    return IntVec2{FoliageTerrainKey(local.x, quads), FoliageTerrainKey(local.y, quads)};
}

ObjectHandle FoliageTerrainGround::ComponentAt(const Vec3d& local) const noexcept {
    for (const double x : {0.0, -FoliageTerrainBorder, FoliageTerrainBorder}) {
        for (const double y : {0.0, -FoliageTerrainBorder, FoliageTerrainBorder}) {
            const ObjectHandle found =
                info_->FindCollisionComponent(KeyAt(local + Vec3d(x, y, 0.0)));
            if (!found.IsNull()) {
                return found;
            }
        }
    }

    return {};
}

Optional<Vec3d> FoliageTerrainGround::SurfaceAt(const Vec3d& local) const noexcept {
    const Optional<double> height =
        terrains_->SampleHeightAt(info_->TerrainGuid(), local.x, local.y);
    return height ? Optional<Vec3d>(place_.TransformPoint(Vec3d(local.x, local.y, *height)))
                  : Optional<Vec3d>();
}

bool FoliageTerrainGround::IsHole(const Vec3d& surface) const noexcept {
    const Vec3d up = place_.rotation.GetUpVector();
    const auto isHit = [&](TerrainRayHoles holes) noexcept {
        return terrains_
            ->RayCast(info_->TerrainGuid(), surface + up * FoliageHoleReach, up * -1.0,
                      FoliageHoleReach * 2.0, holes)
            .HasValue();
    };
    // 면의 모서리를 스쳐 빗나간 것을 구멍으로 보지 않는다.
    return !isHit(TerrainRayHoles::PassThrough) && isHit(TerrainRayHoles::Solid);
}

Optional<Vec3d>
FoliageTerrainGround::NormalAt(const Vec3d& surface,
                               const FoliageNormalSampling* sampling) const noexcept {
    const Guid& terrain = info_->TerrainGuid();
    const Optional<Vec3d> local = LocalOf(surface);
    const Optional<Vec3d> center =
        local ? terrains_->SampleNormalAt(terrain, local->x, local->y) : Optional<Vec3d>();
    if (!center || sampling == nullptr) {
        return center;
    }

    const IntVec2 key = KeyAt(*local);
    FoliageNormalSpread spread(surface, sampling->radius);
    Vec3d sum = *center;
    for (int32 index = 0; index < sampling->sampleCount; ++index) {
        // 월드의 수직선이 아니라 지형의 위쪽 축을 따라 내린다. 기울지 않은 지형에서는 같다.
        const Optional<Vec3d> around = LocalOf(surface + spread.Next());
        if (!around || (sampling->singleComponent && !(KeyAt(*around) == key))) {
            continue;
        }

        if (const Optional<Vec3d> normal =
                terrains_->SampleNormalAt(terrain, around->x, around->y)) {
            sum = sum + *normal;
        }
    }

    const double size = sum.Length();
    return size > math::KindaSmallNumber<double> ? Optional<Vec3d>(sum * (1.0 / size)) : center;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
