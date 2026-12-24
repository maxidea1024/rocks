// 같은 LOD 그룹의 이웃 지형 찾기와 이웃 줄(Docs/Design/Terrain 9.3.1절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainGroupHeights.h"

#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <Terrain/Edit/TerrainNeighborEdges.h>
#include <Terrain/TerrainHeightCodec.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/World/TerrainComponentKeys.h>
#include <TerrainTools/World/TerrainGroupNeighbors.h>
#include <World/World.h>

namespace rocks {

namespace {

// 두 지형을 같은 배치로 보는 허용 차이다(9.3.1절 테이블).
constexpr double TerrainGroupScaleTolerance = 1.0e-5;
constexpr double TerrainGroupAxisTolerance = 1.0e-5;
constexpr double TerrainGroupGridTolerance = 0.01;
constexpr double TerrainGroupHeightTolerance = static_cast<double>(TerrainHeightCodec::HeightScale);
// 칸 차이의 한계다. 넘으면 맞닿을 수 없고 int32 계산이 넘칠 수 있다.
constexpr double TerrainGroupMaxKeyOffset = 1.0e6;

usize TerrainGroupVertexCount(int32 componentSizeQuads) noexcept {
    const usize side = static_cast<usize>(componentSizeQuads) + 1;
    return side * side;
}

// 이웃 높이 평면에서 direction 쪽 바깥 줄 index번 정점의 자리다.
usize TerrainGroupRowSource(int32 componentSizeQuads, usize direction, usize index) noexcept {
    const IntVec2 outside =
        TerrainGroupNeighbors::OutsideVertex(direction, componentSizeQuads, index);
    const IntVec2 offset = TerrainComponentKeys::Neighbors[direction];
    const usize x = static_cast<usize>(outside.x - offset.x * componentSizeQuads);
    const usize y = static_cast<usize>(outside.y - offset.y * componentSizeQuads);
    return y * (static_cast<usize>(componentSizeQuads) + 1) + x;
}

// value에 가장 가까운 칸 차이다. 배수에서 벗어나거나 한계 밖이면(NaN 포함) 거짓이다.
bool TerrainGroupKeyOffset(double vertex, int32 componentSizeQuads, int32& out) noexcept {
    const double quads = static_cast<double>(componentSizeQuads);
    const double key = math::Floor(vertex / quads + 0.5);
    if (!(math::Abs(key) <= TerrainGroupMaxKeyOffset) ||
        !(math::Abs(vertex - key * quads) <= TerrainGroupGridTolerance)) {
        return false;
    }

    out = static_cast<int32>(key);
    return true;
}

} // namespace

TerrainGroupFit TerrainGroupNeighbors::Compare(int32 componentSizeQuads, const Transform& frame,
                                               int32 otherSizeQuads, const Transform& otherFrame,
                                               IntVec2& keyOffset) noexcept {
    if (componentSizeQuads <= 0 || componentSizeQuads != otherSizeQuads) {
        return TerrainGroupFit::ComponentSize;
    }

    const double largest = math::Max(math::Abs(frame.scale.x),
                                     math::Max(math::Abs(frame.scale.y), math::Abs(frame.scale.z)));
    // 역변환은 0이거나 유한하지 않은 scale을 거부한다.
    auto origin = frame.TryInverseTransformPoint(otherFrame.translation);
    if (!origin || !frame.scale.Equals(otherFrame.scale, largest * TerrainGroupScaleTolerance)) {
        return TerrainGroupFit::Scale;
    }

    const Vec3d axes[] = {Vec3d(1.0, 0.0, 0.0), Vec3d(0.0, 1.0, 0.0), Vec3d(0.0, 0.0, 1.0)};
    for (const Vec3d& axis : axes) {
        if (!frame.TransformDirection(axis).Equals(otherFrame.TransformDirection(axis),
                                                   TerrainGroupAxisTolerance)) {
            return TerrainGroupFit::Rotation;
        }
    }

    IntVec2 offset{};
    if (!TerrainGroupKeyOffset(origin.Value().x, componentSizeQuads, offset.x) ||
        !TerrainGroupKeyOffset(origin.Value().y, componentSizeQuads, offset.y)) {
        return TerrainGroupFit::Grid;
    }

    if (!(math::Abs(origin.Value().z) <= TerrainGroupHeightTolerance)) {
        return TerrainGroupFit::Height;
    }

    keyOffset = offset;
    return TerrainGroupFit::Fits;
}

TerrainGroupNeighbors TerrainGroupNeighbors::Held() noexcept {
    TerrainGroupNeighbors group;
    group.inGroup_ = true;
    group.held_ = true;
    return group;
}

Result<TerrainGroupNeighbors> TerrainGroupNeighbors::Find(World& world,
                                                          const Guid& terrainGuid) noexcept {
    using FindResult = Result<TerrainGroupNeighbors>;
    auto* subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    const TerrainInfo* info = subsystem != nullptr ? subsystem->FindInfo(terrainGuid) : nullptr;
    if (info == nullptr) {
        return FindResult::Failure(ErrorCode::NotFound);
    }

    TerrainGroupNeighbors group;
    group.world_ = &world;
    group.componentSizeQuads_ = info->ComponentSizeQuads();
    group.inGroup_ = info->LodGroupKey() != 0;
    if (!group.inGroup_) {
        return FindResult::Success(Move(group));
    }

    Array<Guid> members(TerrainAllocator());
    if (auto listed = subsystem->LodGroupMembers(info->LodGroupKey(), members); !listed) {
        return FindResult::Failure(listed.Error());
    }

    const Optional<Transform> frame = subsystem->TerrainToWorld(terrainGuid);
    if (!frame.HasValue()) {
        return FindResult::Success(Move(group));
    }

    for (const Guid& member : members) {
        if (member == terrainGuid) {
            continue;
        }

        const TerrainInfo* other = subsystem->FindInfo(member);
        const Optional<Transform> otherFrame = subsystem->TerrainToWorld(member);
        if (other == nullptr || !otherFrame.HasValue()) {
            continue;
        }

        TerrainGroupNeighbor neighbor;
        neighbor.terrainGuid = member;
        if (Compare(group.componentSizeQuads_, *frame, other->ComponentSizeQuads(), *otherFrame,
                    neighbor.keyOffset) != TerrainGroupFit::Fits) {
            continue;
        }

        if (auto added = group.terrains_.TryPushBack(neighbor); !added) {
            return FindResult::Failure(added.Error());
        }
    }

    return FindResult::Success(Move(group));
}

IntVec2 TerrainGroupNeighbors::OutsideVertex(usize direction, int32 componentSizeQuads,
                                             usize index) noexcept {
    const IntVec2 offset = TerrainComponentKeys::Neighbors[direction];
    const auto place = [&](int32 step) noexcept {
        if (step == 0) {
            return static_cast<int32>(index);
        }

        return step < 0 ? -1 : componentSizeQuads + 1;
    };
    return IntVec2{place(offset.x), place(offset.y)};
}

Result<void> TerrainGroupNeighbors::CopyRow(Span<const uint16> neighborHeights,
                                            int32 componentSizeQuads, usize direction,
                                            Array<uint16>& out) noexcept {
    out.Clear();
    const usize length = TerrainNeighborEdges::EdgeLength(direction, componentSizeQuads);
    if (auto resized = out.TryResize(length); !resized) {
        return resized;
    }

    for (usize index = 0; index < length; ++index) {
        out[index] = neighborHeights[TerrainGroupRowSource(componentSizeQuads, direction, index)];
    }

    return Result<void>::Success();
}

bool TerrainGroupNeighbors::RowMatches(Span<const uint16> neighborHeights, int32 componentSizeQuads,
                                       usize direction, Span<const uint16> row) noexcept {
    if (row.Size() != TerrainNeighborEdges::EdgeLength(direction, componentSizeQuads)) {
        return false;
    }

    for (usize index = 0; index < row.Size(); ++index) {
        if (row[index] !=
            neighborHeights[TerrainGroupRowSource(componentSizeQuads, direction, index)]) {
            return false;
        }
    }

    return true;
}

Optional<TerrainGroupCell> TerrainGroupNeighbors::FindCell(IntVec2 key) const noexcept {
    if (terrains_.IsEmpty()) {
        return Optional<TerrainGroupCell>();
    }

    const auto* subsystem = world_->GetSubsystem<TerrainWorldSubsystem>();
    for (const TerrainGroupNeighbor& neighbor : terrains_) {
        const TerrainInfo* info =
            subsystem != nullptr ? subsystem->FindInfo(neighbor.terrainGuid) : nullptr;
        if (info == nullptr) {
            continue;
        }

        const IntVec2 otherKey = key - neighbor.keyOffset;
        const ObjectHandle component = info->FindComponent(otherKey);
        if (!component.IsNull()) {
            return Optional<TerrainGroupCell>(
                TerrainGroupCell{neighbor.terrainGuid, component, otherKey});
        }
    }

    return Optional<TerrainGroupCell>();
}

bool TerrainGroupNeighbors::IsRowCurrent(const TerrainGroupCell& cell, usize direction,
                                         const TerrainNeighborEdge& edge) const noexcept {
    if (edge.IsEmpty() || edge.terrainGuid != cell.terrainGuid) {
        return false;
    }

    bool matches = true;
    (void)TerrainGroupReadHeights(
        *world_, cell.component, TerrainGroupVertexCount(componentSizeQuads_),
        [&](Span<const uint16> heights) noexcept {
            matches = RowMatches(heights, componentSizeQuads_, direction, edge.heights.View());
        });
    return matches;
}

bool TerrainGroupNeighbors::KeepsRow(const Guid& source) const noexcept {
    if (held_) {
        return true;
    }

    if (!inGroup_ || source == Guid{}) {
        return false;
    }

    // 에디터가 레벨의 일부만 열 때 정한다(9.8.1절): 주인은 로드돼 있고 region만 내려간 이웃의 줄은
    // 둔다.
    const auto* subsystem = world_->GetSubsystem<TerrainWorldSubsystem>();
    return subsystem != nullptr && subsystem->FindInfo(source) == nullptr;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
