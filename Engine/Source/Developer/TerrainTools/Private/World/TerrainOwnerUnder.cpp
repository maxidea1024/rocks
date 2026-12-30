// 붙일 지형 고르기(Docs/Design/Terrain 15.8절, 18.9절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainOwnerUnder.h"

#include <Core/Math/IntVector.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Transform.h>
#include <Core/Optional.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <World/World.h>

namespace rocks {

namespace {

int32 OwnerUnderCell(double vertex, int32 quads) noexcept {
    // 지형의 칸 번호는 이보다 훨씬 작다.
    constexpr double CellLimit = 1.0e6;
    return static_cast<int32>(
        math::Clamp(math::Floor(vertex / static_cast<double>(quads)), -CellLimit, CellLimit));
}

bool OwnerUnderIsInLevel(World& world, ObjectHandle owner, ObjectHandle level) noexcept {
    if (level.IsNull()) {
        return true;
    }

    auto own = world.GetActorLevel(owner);
    return own && own.Value() == level;
}

} // namespace

ObjectHandle TerrainOwnerUnder(World& world, TerrainWorldSubsystem& subsystem,
                               const Vec3d& location, ObjectHandle level) noexcept {
    ObjectHandle first{};
    for (usize index = 0; index < subsystem.InfoCount(); ++index) {
        const TerrainInfo& info = subsystem.InfoAt(index);
        if (info.Owner().IsNull() || !OwnerUnderIsInLevel(world, info.Owner(), level)) {
            continue;
        }

        if (first.IsNull()) {
            first = info.Owner();
        }

        const Optional<Transform> frame = subsystem.TerrainToWorld(info.TerrainGuid());
        if (!frame || info.ComponentSizeQuads() <= 0) {
            continue;
        }

        // 크기가 0인 지형은 원점 아래인지 알 수 없다.
        const auto local = frame->TryInverseTransformPoint(location);
        if (!local) {
            continue;
        }

        const IntVec2 key{OwnerUnderCell(local.Value().x, info.ComponentSizeQuads()),
                          OwnerUnderCell(local.Value().y, info.ComponentSizeQuads())};
        if (!info.FindComponent(key).IsNull()) {
            return info.Owner();
        }
    }

    return first;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
