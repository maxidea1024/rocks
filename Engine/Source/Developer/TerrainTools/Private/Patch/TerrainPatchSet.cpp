// 지형 하나의 패치 목록(Docs/Design/Terrain 15.5절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "../World/TerrainWorldNames.h"
#include "TerrainPatchStateKey.h"
#include "TerrainPatchTextureRead.h"
#include "TerrainPatchVertexRect.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/EditLayers/TerrainPatchLayer.generated.h>
#include <Terrain/EditLayers/TerrainToolTargetType.h>
#include <Terrain/Patches/TerrainCircleHeightPatch.h>
#include <Terrain/Patches/TerrainPatchComponent.generated.h>
#include <Terrain/Patches/TerrainPatchImageSource.h>
#include <Terrain/Patches/TerrainTexturePatch.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/TerrainHeightCodec.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Merge/TerrainAlphaCodec.h>
#include <TerrainTools/Patch/TerrainPatchSet.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr uint8 PatchFullWeight = 255;
constexpr AssetId PatchHoleLayers[] = {EngineTerrainHoleLayerId};

// 키는 레벨 안의 값이므로 같은 레벨을 둘 넣었을 때는 레벨 인스턴스가 가른다.
bool PatchLess(const TerrainPatch& left, const TerrainPatch& right) noexcept {
    if (left.priority != right.priority) {
        return left.priority < right.priority;
    }

    return left.key != right.key ? GuidLess(left.key, right.key)
                                 : GuidLess(left.levelInstance, right.levelInstance);
}

// 병합에 넣는 값의 해시다. 순서를 정하는 우선순위와 붙은 layer도 든다. 굳힌 double의 끝자리는
// 결과에 영향이 없으므로 float으로 줄여 넣는다.
ContentHash PatchCircleState(const TerrainPatch& patch, TerrainMergeKind kind) noexcept {
    TerrainPatchStateKey key(TerrainPatchSet::Version, kind);
    key.Add(patch.layer);
    key.Add(patch.priority);
    key.Add(static_cast<float>(patch.circle.center.x));
    key.Add(static_cast<float>(patch.circle.center.y));
    key.Add(static_cast<float>(patch.circle.radius));
    if (kind == TerrainMergeKind::Heightmap) {
        key.Add(static_cast<float>(patch.circle.falloff));
        key.Add(patch.height);
    } else {
        for (const AssetId& layer : PatchHoleLayers) {
            key.Add(layer.value);
        }
    }

    return key.Finish();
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
    const double reach = out.editVisibility ? radius : radius + falloff;
    out.vertices = TerrainPatchVertexRect(out.circle.center - Vec2d(reach, reach),
                                          out.circle.center + Vec2d(reach, reach));
    return Result<void>::Success();
}

// 패치 하나를 읽는다. 이 지형에 붙은 유효한 패치가 아니면 거짓이다.
Result<bool> PatchRead(World& world, const TerrainPatchTextureContext& context,
                       const TerrainPatchComponent& patch, TerrainPatch& out) noexcept {
    using ReadResult = Result<bool>;
    if (!patch.IsPatchEnabled() || patch.TerrainRef().IsNull()) {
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

    if (world.Resolve(terrain.Value(), level.Value()) != context.info.Owner()) {
        return ReadResult::Success(false);
    }

    auto key = patch.PatchKey();
    if (!key) {
        return ReadResult::Failure(key.Error());
    }

    const TerrainCircleHeightPatch* const circle = patch.AsCircle();
    const TerrainTexturePatch* const texture = patch.AsTexture();
    if (circle == nullptr && texture == nullptr) {
        return ReadResult::Success(false);
    }

    out.key = key.Value();
    out.layer = patch.EditLayer();
    out.component = patch.Handle();
    out.levelObject = level.Value();
    out.priority = patch.Priority();
    if (!math::IsFinite(out.priority)) {
        return ReadResult::Failure(ErrorCode::InvalidArgument);
    }

    auto asset = world.GetLevelAsset(level.Value());
    auto instance = world.GetLevelInstanceGuid(level.Value());
    if (!asset || !instance) {
        return ReadResult::Failure(!asset ? asset.Error() : instance.Error());
    }

    out.level = asset.Value();
    out.levelInstance = instance.Value();
    if (texture != nullptr) {
        return ReadTerrainTexturePatch(context, *texture, out);
    }

    if (auto read = PatchReadCircle(*circle, context.frame, out); !read) {
        return ReadResult::Failure(read.Error());
    }

    const TerrainMergeKind kind =
        out.editVisibility ? TerrainMergeKind::Weightmap : TerrainMergeKind::Heightmap;
    (out.editVisibility ? out.weightState : out.heightState) = PatchCircleState(out, kind);
    return ReadResult::Success(true);
}

} // namespace

TerrainPatchSet::TerrainPatchSet(const TerrainInfo& info) noexcept
    : terrainGuid_(info.TerrainGuid()), componentSizeQuads_(info.ComponentSizeQuads()) {
}

Result<TerrainPatchSet> TerrainPatchSet::Collect(World& world, const TerrainInfo& info) noexcept {
    using CollectResult = Result<TerrainPatchSet>;
    auto* const subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr || info.Owner().IsNull()) {
        return CollectResult::Failure(ErrorCode::NotFound);
    }

    TerrainPatchSet set(info);
    set.images_ = subsystem->PatchImages();
    if (auto read = set.ReadLevels(world); !read) {
        return CollectResult::Failure(read.Error());
    }

    if (auto read = set.ReadLayers(world, info.Owner()); !read) {
        return CollectResult::Failure(read.Error());
    }

    if (subsystem->Patches().IsEmpty() || set.layers_.IsEmpty()) {
        return CollectResult::Success(Move(set));
    }

    const Optional<Transform> frame = subsystem->TerrainToWorld(info.TerrainGuid());
    if (!frame) {
        return CollectResult::Failure(ErrorCode::NotFound);
    }

    if (frame->scale.x == 0.0 || frame->scale.y == 0.0 || frame->scale.z == 0.0) {
        Log::Error(LogTerrainTools,
                   "Terrain {Terrain} patches cannot be applied: the terrain has a zero scale",
                   info.TerrainGuid());
        return CollectResult::Failure(ErrorCode::InvalidArgument);
    }

    const TerrainPatchTextureContext context{info, *frame, set.images_};
    for (const ObjectHandle handle : subsystem->Patches()) {
        TerrainPatch patch;
        auto read = world.With<TerrainPatchComponent>(
            handle, [&](TerrainPatchComponent& component) noexcept -> Result<bool> {
                bool isBound = false;
                for (const PatchLayer& layer : set.layers_) {
                    isBound = isBound || layer.guid == component.EditLayer();
                }

                return isBound ? PatchRead(world, context, component, patch)
                               : Result<bool>::Success(false);
            });
        // 유한하지 않은 값이다. 이 패치만 빼고 나머지는 병합한다.
        if (!read && read.Error() == ErrorCode::InvalidArgument) {
            Log::Warning(
                LogTerrainTools,
                "Terrain {Terrain} ignores patch '{Patch}': its priority, size or location "
                "is not a finite number",
                info.TerrainGuid(), TerrainWorldObjectName(world, handle).View());
            continue;
        }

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

        if (auto added = set.patches_.TryPushBack(Move(patch)); !added) {
            return CollectResult::Failure(added.Error());
        }
    }

    set.patches_.Sort(&PatchLess);
    return CollectResult::Success(Move(set));
}

void TerrainPatchSet::KeepBefore(const TerrainPatch& place) noexcept {
    // layers_는 아래부터다.
    const auto rank = [&](const Guid& layer) noexcept {
        usize index = 0;
        while (index < layers_.Size() && layers_[index].guid != layer) {
            ++index;
        }

        return index;
    };
    const usize own = rank(place.layer);
    for (usize index = patches_.Size(); index > 0; --index) {
        const TerrainPatch& patch = patches_[index - 1];
        const usize at = rank(patch.layer);
        if (at > own || (at == own && !PatchLess(patch, place))) {
            (void)patches_.TryRemoveAt(index - 1);
        }
    }
}

Result<void> TerrainPatchSet::Touching(const Guid& layer, IntVec2 component,
                                       Array<uint32>& out) const noexcept {
    out.Clear();
    for (usize index = 0; index < patches_.Size(); ++index) {
        if (patches_[index].layer != layer || !Touches(patches_[index], component)) {
            continue;
        }

        if (auto added = out.TryPushBack(static_cast<uint32>(index)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Span<const AssetId> TerrainPatchSet::PaintLayers(uint32 patch) const noexcept {
    const TerrainPatch& value = patches_[patch];
    if (value.texture) {
        return value.texture->paintLayers.View();
    }

    return value.editVisibility ? Span<const AssetId>(PatchHoleLayers) : Span<const AssetId>();
}

ErrorCode TerrainPatchSet::HeightTextureFailure(uint32 patch) const noexcept {
    const TerrainPatch& value = patches_[patch];
    return value.texture && value.texture->height ? value.texture->height->layer.Failure()
                                                  : ErrorCode::None;
}

ErrorCode TerrainPatchSet::WeightTextureFailure(uint32 patch,
                                                const AssetId& paintLayer) const noexcept {
    const TerrainPatch& value = patches_[patch];
    const TerrainPatchWeightTexture* const texture =
        value.texture ? value.texture->FindWeight(paintLayer) : nullptr;
    return texture != nullptr ? texture->layer.Failure() : ErrorCode::None;
}

Result<void> TerrainPatchSet::FillHeights(uint32 patch, IntVec2 component, Span<uint16> heights,
                                          Span<uint16> alpha) const noexcept {
    if (!AffectsHeights(patch) || !IsVertexCount(heights.Size()) || !IsVertexCount(alpha.Size())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const TerrainPatch& value = patches_[patch];
    if (!value.texture) {
        ForEachVertex(component, [&](usize vertex, int32 x, int32 y) noexcept {
            heights[vertex] = value.height;
            alpha[vertex] = TerrainAlphaCodec::Pack(value.circle.AlphaAt(x, y),
                                                    TerrainAlphaCodec::FlagAlphaBlend);
        });
        return Result<void>::Success();
    }

    if (const ErrorCode failure = HeightTextureFailure(patch); failure != ErrorCode::None) {
        return Result<void>::Failure(failure);
    }

    const TerrainPatchHeightTexture& texture = *value.texture->height;
    ForEachVertex(component, [&](usize vertex, int32 x, int32 y) noexcept {
        const double strength = texture.layer.AlphaAt(x, y);
        // 바꾸지 않는 정점의 텍스처는 읽지 않는다.
        heights[vertex] =
            strength > 0.0 ? texture.HeightAt(x, y) : TerrainHeightCodec::DefaultHeight;
        alpha[vertex] =
            TerrainAlphaCodec::Pack(static_cast<float>(strength), texture.layer.blendFlags);
    });
    return Result<void>::Success();
}

Result<bool> TerrainPatchSet::FillWeights(uint32 patch, const AssetId& paintLayer, float layerAlpha,
                                          IntVec2 component, Span<uint8> weights,
                                          Span<uint16> alpha) const noexcept {
    if (!IsVertexCount(weights.Size()) || !IsVertexCount(alpha.Size())) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    const TerrainPatch& value = patches_[patch];
    if (value.texture) {
        const TerrainPatchWeightTexture* const texture = value.texture->FindWeight(paintLayer);
        if (texture == nullptr) {
            return Result<bool>::Success(false);
        }

        if (const ErrorCode failure = texture->layer.Failure(); failure != ErrorCode::None) {
            return Result<bool>::Failure(failure);
        }

        ForEachVertex(component, [&](usize vertex, int32 x, int32 y) noexcept {
            const double strength = texture->layer.AlphaAt(x, y);
            weights[vertex] = strength > 0.0 ? texture->WeightAt(x, y) : uint8{0};
            alpha[vertex] = TerrainAlphaCodec::Pack(static_cast<float>(strength * layerAlpha),
                                                    texture->layer.blendFlags);
        });
        return Result<bool>::Success(true);
    }

    if (!value.editVisibility || paintLayer != EngineTerrainHoleLayerId) {
        return Result<bool>::Success(false);
    }

    const uint16 full = TerrainAlphaCodec::Pack(layerAlpha, TerrainAlphaCodec::FlagAdditive);
    ForEachVertex(component, [&](usize vertex, int32 x, int32 y) noexcept {
        weights[vertex] = value.circle.Contains(x, y) ? PatchFullWeight : 0;
        alpha[vertex] = full;
    });
    return Result<bool>::Success(true);
}

template <class Fill>
void TerrainPatchSet::ForEachVertex(IntVec2 component, Fill&& fill) const noexcept {
    const int32 side = componentSizeQuads_ + 1;
    const IntVec2 base{component.x * componentSizeQuads_, component.y * componentSizeQuads_};
    usize vertex = 0;
    for (int32 y = 0; y < side; ++y) {
        for (int32 x = 0; x < side; ++x, ++vertex) {
            fill(vertex, base.x + x, base.y + y);
        }
    }
}

bool TerrainPatchSet::Touches(const TerrainPatch& patch, IntVec2 component) const noexcept {
    const int64 quads = componentSizeQuads_;
    const int64 minX = component.x * quads;
    const int64 minY = component.y * quads;
    return patch.vertices.max.x >= minX && patch.vertices.min.x <= minX + quads &&
           patch.vertices.max.y >= minY && patch.vertices.min.y <= minY + quads;
}

Result<void> TerrainPatchSet::ReadLayers(World& world, ObjectHandle owner) noexcept {
    return world.With<Terrain>(owner, [&](Terrain& terrain) noexcept -> Result<void> {
        for (usize index = 0; index < terrain.editLayers.Size(); ++index) {
            auto added = world.With<TerrainPatchLayer>(
                terrain.editLayers[index], [&](TerrainPatchLayer& layer) noexcept {
                    PatchLayer read;
                    read.guid = layer.guid;
                    read.visible = layer.visible;
                    read.heightAlpha = layer.AlphaForTargetType(TerrainToolTargetType::Heightmap);
                    read.weightAlpha = layer.AlphaForTargetType(TerrainToolTargetType::Weightmap);
                    return layers_.TryPushBack(read);
                });
            if (!added && added.Error() != ErrorCode::TypeMismatch) {
                return added;
            }
        }

        return Result<void>::Success();
    });
}

Result<void> TerrainPatchSet::ReadLevels(World& world) noexcept {
    ErrorCode failure = ErrorCode::None;
    world.ForEachLevel([&](ObjectHandle level) noexcept {
        auto pending = world.IsLevelPendingDestroy(level);
        if (failure != ErrorCode::None || (pending && pending.Value())) {
            return;
        }

        auto asset = world.GetLevelAsset(level);
        auto instance = world.GetLevelInstanceGuid(level);
        if (!asset || !instance) {
            failure = !asset ? asset.Error() : instance.Error();
        } else if (auto added = levels_.TryPushBack({asset.Value(), instance.Value()}); !added) {
            failure = added.Error();
        }
    });
    return failure == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(failure);
}

bool TerrainPatchSet::IsVertexCount(usize count) const noexcept {
    const usize side = static_cast<usize>(componentSizeQuads_) + 1;
    return count == side * side;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
