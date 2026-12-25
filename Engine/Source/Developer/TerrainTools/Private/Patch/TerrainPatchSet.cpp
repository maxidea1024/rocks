// 지형 하나의 패치 목록(Docs/Design/Terrain 15.5절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "../World/TerrainWorldNames.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/EditLayers/TerrainPatchLayer.generated.h>
#include <Terrain/Patches/TerrainCircleHeightPatch.h>
#include <Terrain/Patches/TerrainPatchComponent.generated.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/TerrainHeightCodec.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Merge/TerrainAlphaCodec.h>
#include <TerrainTools/Patch/TerrainPatchSet.h>
#include <World/World.h>

namespace rocks {

namespace {

// 정점 번호로 바꿀 수 있는 범위다(칸 계산이 int32를 넘지 않는다).
constexpr double PatchVertexLimit = 1073741824.0;
constexpr uint8 PatchFullWeight = 255;
constexpr AssetId PatchHoleLayers[] = {EngineTerrainHoleLayerId};

bool PatchLess(const TerrainPatch& left, const TerrainPatch& right) noexcept {
    return left.priority != right.priority ? left.priority < right.priority
                                           : GuidLess(left.key, right.key);
}

int32 PatchVertex(double value) noexcept {
    return static_cast<int32>(math::Clamp(value, -PatchVertexLimit, PatchVertexLimit));
}

// 중심에서 reach 안의 정점 모두를 덮는 사각형이다.
TerrainVertexRect PatchRect(const Vec2d& center, double reach) noexcept {
    return TerrainVertexRect{IntVec2{PatchVertex(math::Floor(center.x - reach)),
                                     PatchVertex(math::Floor(center.y - reach))},
                             IntVec2{PatchVertex(math::Ceil(center.x + reach)),
                                     PatchVertex(math::Ceil(center.y + reach))}};
}

// 주인의 패치 layer GUID를 모은다.
Result<void> PatchReadLayers(World& world, ObjectHandle owner, Array<Guid>& out) noexcept {
    return world.With<Terrain>(owner, [&](Terrain& terrain) noexcept -> Result<void> {
        for (usize index = 0; index < terrain.editLayers.Size(); ++index) {
            auto added = world.With<TerrainPatchLayer>(
                terrain.editLayers[index],
                [&](TerrainPatchLayer& layer) noexcept { return out.TryPushBack(layer.guid); });
            if (!added && added.Error() != ErrorCode::TypeMismatch) {
                return added;
            }
        }

        return Result<void>::Success();
    });
}

// 원 패치를 지형 정점 공간으로 옮긴다(UE CircleHeightPatchPS의 입력).
Result<void> PatchReadCircle(const TerrainCircleHeightPatch& circle, const Transform& frame,
                             TerrainPatch& out) noexcept {
    const auto placed = frame.TryInverseTransformPoint(circle.WorldLocation());
    if (!placed) {
        return Result<void>::Failure(placed.Error());
    }

    const Vec3d center = placed.Value();
    const double scale = math::Abs(circle.WorldScale3D().x) / math::Abs(frame.scale.x);
    // 정점 하나만큼 넓혀 원에 걸친 삼각형까지 평평하게 한다.
    const double expand = circle.IsRadiusExclusive() ? 0.0 : 1.0;
    const double radius = static_cast<double>(circle.Radius()) * scale + expand;
    const double falloff = static_cast<double>(circle.Falloff()) * scale + expand;
    if (!math::IsFinite(center.x) || !math::IsFinite(center.y) || !math::IsFinite(center.z) ||
        !math::IsFinite(radius) || !math::IsFinite(falloff)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    out.circle.center = Vec2d(center.x, center.y);
    out.circle.radius = radius;
    out.circle.falloff = falloff;
    out.editVisibility = circle.EditsVisibility();
    out.height = TerrainHeightCodec::FromLocalHeight(static_cast<float>(center.z));
    out.vertices = PatchRect(out.circle.center, out.editVisibility ? radius : radius + falloff);
    return Result<void>::Success();
}

// 패치 하나를 읽는다. 이 지형에 붙은 유효한 패치가 아니면 거짓이다.
Result<bool> PatchRead(World& world, const TerrainInfo& info, const Transform& frame,
                       Span<const Guid> layers, const TerrainPatchComponent& patch,
                       TerrainPatch& out) noexcept {
    using ReadResult = Result<bool>;
    if (!patch.IsPatchEnabled() || patch.TerrainRef().IsNull()) {
        return ReadResult::Success(false);
    }

    bool isBound = false;
    for (const Guid& layer : layers) {
        isBound = isBound || layer == patch.EditLayer();
    }

    if (!isBound) {
        return ReadResult::Success(false);
    }

    auto terrain = patch.TerrainRef().ToRef(TerrainAllocator());
    if (!terrain) {
        return ReadResult::Failure(terrain.Error());
    }

    auto level = world.GetActorLevel(patch.GetOwner());
    if (!level) {
        return ReadResult::Failure(level.Error());
    }

    if (world.Resolve(terrain.Value(), level.Value()) != info.Owner()) {
        return ReadResult::Success(false);
    }

    auto key = patch.PatchKey();
    if (!key) {
        return ReadResult::Failure(key.Error());
    }

    const TerrainCircleHeightPatch* const circle = patch.AsCircle();
    if (circle == nullptr) {
        return ReadResult::Success(false);
    }

    out.key = key.Value();
    out.layer = patch.EditLayer();
    out.component = patch.Handle();
    out.priority = patch.Priority();
    if (!math::IsFinite(out.priority)) {
        return ReadResult::Failure(ErrorCode::InvalidArgument);
    }

    if (auto read = PatchReadCircle(*circle, frame, out); !read) {
        return ReadResult::Failure(read.Error());
    }

    return ReadResult::Success(true);
}

} // namespace

TerrainPatchSet::TerrainPatchSet(int32 componentSizeQuads) noexcept
    : componentSizeQuads_(componentSizeQuads) {
}

Result<TerrainPatchSet> TerrainPatchSet::Collect(World& world, const TerrainInfo& info) noexcept {
    using CollectResult = Result<TerrainPatchSet>;
    auto* const subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr || info.Owner().IsNull()) {
        return CollectResult::Failure(ErrorCode::NotFound);
    }

    TerrainPatchSet set(info.ComponentSizeQuads());
    if (subsystem->Patches().IsEmpty()) {
        return CollectResult::Success(Move(set));
    }

    const Optional<Transform> frame = subsystem->TerrainToWorld(info.TerrainGuid());
    if (!frame) {
        return CollectResult::Failure(ErrorCode::NotFound);
    }

    Array<Guid> layers(TerrainAllocator());
    if (auto read = PatchReadLayers(world, info.Owner(), layers); !read) {
        return CollectResult::Failure(read.Error());
    }

    if (layers.IsEmpty()) {
        return CollectResult::Success(Move(set));
    }

    if (frame->scale.x == 0.0 || frame->scale.y == 0.0 || frame->scale.z == 0.0) {
        Log::Error(LogTerrainTools,
                   "Terrain {Terrain} patches cannot be applied: the terrain has a zero scale",
                   info.TerrainGuid());
        return CollectResult::Failure(ErrorCode::InvalidArgument);
    }

    for (const ObjectHandle handle : subsystem->Patches()) {
        TerrainPatch patch;
        auto read = world.With<TerrainPatchComponent>(
            handle, [&](TerrainPatchComponent& component) noexcept -> Result<bool> {
                return PatchRead(world, info, *frame, layers.View(), component, patch);
            });
        if (!read) {
            Log::Error(LogTerrainTools,
                       "Terrain {Terrain} patch '{Patch}' could not be read: {Error}",
                       info.TerrainGuid(), TerrainWorldObjectName(world, handle).View(),
                       ErrorCodeName(read.Error()));
            return CollectResult::Failure(read.Error());
        }

        if (!read.Value()) {
            continue;
        }

        if (auto added = set.patches_.TryPushBack(patch); !added) {
            return CollectResult::Failure(added.Error());
        }
    }

    set.patches_.Sort(&PatchLess);
    return CollectResult::Success(Move(set));
}

Result<void> TerrainPatchSet::Touching(const Guid& layer, IntVec2 component,
                                       Array<uint32>& out) const noexcept {
    out.Clear();
    const int64 quads = componentSizeQuads_;
    const int64 minX = component.x * quads;
    const int64 minY = component.y * quads;
    for (usize index = 0; index < patches_.Size(); ++index) {
        const TerrainPatch& patch = patches_[index];
        if (patch.layer != layer || patch.vertices.max.x < minX ||
            patch.vertices.min.x > minX + quads || patch.vertices.max.y < minY ||
            patch.vertices.min.y > minY + quads) {
            continue;
        }

        if (auto added = out.TryPushBack(static_cast<uint32>(index)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Span<const AssetId> TerrainPatchSet::PaintLayers(uint32 patch) const noexcept {
    return patches_[patch].editVisibility ? Span<const AssetId>(PatchHoleLayers)
                                          : Span<const AssetId>();
}

Result<void> TerrainPatchSet::FillHeights(uint32 patch, IntVec2 component, Span<uint16> heights,
                                          Span<uint16> alpha) const noexcept {
    if (!AffectsHeights(patch) || !IsVertexCount(heights.Size()) || !IsVertexCount(alpha.Size())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const TerrainPatch& value = patches_[patch];
    const int32 side = componentSizeQuads_ + 1;
    const IntVec2 base{component.x * componentSizeQuads_, component.y * componentSizeQuads_};
    usize vertex = 0;
    for (int32 y = 0; y < side; ++y) {
        for (int32 x = 0; x < side; ++x, ++vertex) {
            heights[vertex] = value.height;
            alpha[vertex] = TerrainAlphaCodec::Pack(value.circle.AlphaAt(base.x + x, base.y + y),
                                                    TerrainAlphaCodec::FlagAlphaBlend);
        }
    }

    return Result<void>::Success();
}

Result<bool> TerrainPatchSet::FillWeights(uint32 patch, const AssetId& paintLayer, float layerAlpha,
                                          IntVec2 component, Span<uint8> weights,
                                          Span<uint16> alpha) const noexcept {
    if (!IsVertexCount(weights.Size()) || !IsVertexCount(alpha.Size())) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    const TerrainPatch& value = patches_[patch];
    if (!value.editVisibility || paintLayer != EngineTerrainHoleLayerId) {
        return Result<bool>::Success(false);
    }

    const int32 side = componentSizeQuads_ + 1;
    const IntVec2 base{component.x * componentSizeQuads_, component.y * componentSizeQuads_};
    const uint16 full = TerrainAlphaCodec::Pack(layerAlpha, TerrainAlphaCodec::FlagAdditive);
    usize vertex = 0;
    for (int32 y = 0; y < side; ++y) {
        for (int32 x = 0; x < side; ++x, ++vertex) {
            weights[vertex] = value.circle.Contains(base.x + x, base.y + y) ? PatchFullWeight : 0;
            alpha[vertex] = full;
        }
    }

    return Result<bool>::Success(true);
}

bool TerrainPatchSet::IsVertexCount(usize count) const noexcept {
    const usize side = static_cast<usize>(componentSizeQuads_) + 1;
    return count == side * side;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
