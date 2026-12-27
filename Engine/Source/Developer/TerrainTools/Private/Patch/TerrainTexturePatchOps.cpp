// 텍스처 패치에 땅을 담는 조작과 칸에 맞추기(Docs/Design/Terrain 15.9절 — UE
// LandscapeTexturePatch.cpp RequestReinitializeHeight, RequestReinitializeWeights,
// SnapToLandscape).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "../World/TerrainEditLayerOpsShared.h"
#include "../World/TerrainWorldNames.h"
#include "TerrainPatchBase.h"
#include "TerrainPatchEditItems.h"
#include "TerrainPatchHeightRounding.h"
#include "TerrainTexturePatchPlacement.h"

#include <Base/Guid.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Object/EditObjects.h>
#include <Object/ObjectRegistry.h>
#include <Object/ValueCopy.h>
#include <Terrain/Patches/TerrainPatchData.h>
#include <Terrain/Patches/TerrainTexturePatch.generated.h>
#include <Terrain/Patches/TerrainTexturePatch.h>
#include <Terrain/Patches/TerrainWeightPatch.generated.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/TerrainHeightCodec.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Patch/TerrainPatch.h>
#include <TerrainTools/Patch/TerrainPatchBinding.h>
#include <TerrainTools/Patch/TerrainPatchProblem.h>
#include <TerrainTools/Patch/TerrainTexturePatchOps.h>
#include <World/EntityRef.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks {

namespace {

using PatchOpsResult = Result<TerrainTexturePatchRefusal>;

// 패치가 가리키는 지형이다.
struct PatchOpsTerrain {
    Guid terrainGuid;
    // 정점 공간 → world다.
    Transform frame;
};

// 땅을 담을 패치에서 읽은 값이다.
struct PatchOpsTarget {
    TerrainPatch place;
    TerrainPatchUvMapping uv;
    // 담을 해상도와 자르기 전의 해상도다.
    IntVec2 size;
    IntVec2 wantedSize;
    // heightmap 값 = 32768 + scale · (저장 값 − 32768) + offset.
    double scale = 1.0;
    double offset = 0.0;
    bool isEnabled = false;
    bool usesHeightAsset = false;
    bool hasSize = false;
};

// 담을 칠 layer 하나다.
struct PatchOpsPaintLayer {
    Name name;
    AssetId layerInfo;
    // 지형의 목록에도 패치에도 없는 구멍이다. 구멍이 있을 때만 담는다.
    bool isOptional = false;
    // 담은 값이다. 담지 않으면 null이다.
    SharedPtr<const TerrainPatchData> data;
};

PatchOpsResult PatchOpsRefuse(TerrainTexturePatchRefusal refusal) noexcept {
    return PatchOpsResult::Success(refusal);
}

PatchOpsResult PatchOpsFail(World& world, ObjectHandle patch, StringView operation,
                            ErrorCode error) noexcept {
    Log::Error(LogTerrainTools,
               "Terrain patch '{Patch}' of actor '{Actor}' could not {Operation}: "
               "{Error}",
               TerrainWorldObjectName(world, patch).View(),
               TerrainWorldObjectName(world, world.GetOwningActor(patch)).View(), operation,
               ErrorCodeName(error));
    return PatchOpsResult::Failure(error);
}

// patch가 가리키는 지형을 찾는다. 없으면 비었다.
Result<Optional<PatchOpsTerrain>> PatchOpsFindTerrain(World& world, ObjectHandle patch) noexcept {
    using FoundResult = Result<Optional<PatchOpsTerrain>>;
    EntityRef reference(TerrainAllocator());
    auto read = world.With<TerrainTexturePatch>(
        patch, [&](TerrainTexturePatch& value) noexcept -> Result<void> {
            auto made = value.TerrainRef().ToRef(TerrainAllocator());
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            reference = Move(made.Value());
            return Result<void>::Success();
        });
    if (!read) {
        return FoundResult::Failure(read.Error());
    }

    auto level = world.GetActorLevel(world.GetOwningActor(patch));
    if (!level) {
        return FoundResult::Failure(level.Error());
    }

    auto* const subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    const ObjectHandle owner = world.Resolve(reference, level.Value());
    for (usize index = 0; subsystem != nullptr && !owner.IsNull() && index < subsystem->InfoCount();
         ++index) {
        if (subsystem->InfoAt(index).Owner() != owner) {
            continue;
        }

        const Guid terrainGuid = subsystem->InfoAt(index).TerrainGuid();
        const Optional<Transform> frame = subsystem->TerrainToWorld(terrainGuid);
        return FoundResult::Success(frame ? Optional<PatchOpsTerrain>({terrainGuid, *frame})
                                          : Optional<PatchOpsTerrain>());
    }

    return FoundResult::Success(Optional<PatchOpsTerrain>());
}

bool PatchOpsHasSize(const TerrainTexturePatch& patch, const Transform& frame) noexcept {
    const Vec3d scale = patch.WorldScale3D();
    const Vec2d& coverage = patch.UnscaledCoverage();
    return frame.scale.x != 0.0 && frame.scale.y != 0.0 && frame.scale.z != 0.0 && scale.x != 0.0 &&
           scale.y != 0.0 && coverage.x > 0.0 && coverage.y > 0.0;
}

// 지형에 놓인 자리와 섞는 순서를 읽는다.
Result<void> PatchOpsReadTarget(World& world, ObjectHandle patch, const PatchOpsTerrain& terrain,
                                PatchOpsTarget& out) noexcept {
    auto level = world.GetActorLevel(world.GetOwningActor(patch));
    if (!level) {
        return Result<void>::Failure(level.Error());
    }

    auto instance = world.GetLevelInstanceGuid(level.Value());
    if (!instance) {
        return Result<void>::Failure(instance.Error());
    }

    out.place.levelInstance = instance.Value();
    return world.With<TerrainTexturePatch>(
        patch, [&](TerrainTexturePatch& value) noexcept -> Result<void> {
            auto key = value.PatchKey();
            if (!key) {
                return Result<void>::Failure(key.Error());
            }

            out.place.key = key.Value();
            out.place.layer = value.EditLayer();
            out.place.priority = value.Priority();
            out.isEnabled = value.IsPatchEnabled();
            out.usesHeightAsset = value.HeightSource() == TerrainPatchSourceKind::TextureAsset;
            out.hasSize = PatchOpsHasSize(value, terrain.frame);
            if (!out.hasSize) {
                return Result<void>::Success();
            }

            const auto placed = TerrainTexturePatchPlacement::Of(value, terrain.frame);
            const auto offset = TerrainTexturePatchPlacement::ZeroHeight(value, terrain.frame);
            if (!placed || !offset) {
                return Result<void>::Failure(!placed ? placed.Error() : offset.Error());
            }

            out.wantedSize = value.InitialResolution(&terrain.frame);
            out.size = IntVec2(math::Clamp(out.wantedSize.x, 1, TerrainPatchData::MaxSize),
                               math::Clamp(out.wantedSize.y, 1, TerrainPatchData::MaxSize));
            out.hasSize = placed.Value().IsUsable();
            out.uv = placed.Value().Shape(out.size).uv;
            out.offset = offset.Value();
            out.scale = value.AppliesComponentZScale() ? value.WorldScale3D().z : 1.0;
            return Result<void>::Success();
        });
}

// 땅을 담을 수 있는지 보고 읽을 값을 out에 둔다.
Result<TerrainTexturePatchRefusal> PatchOpsPrepare(World& world, ObjectHandle patch,
                                                   PatchOpsTerrain& terrain,
                                                   PatchOpsTarget& out) noexcept {
    auto found = PatchOpsFindTerrain(world, patch);
    if (!found) {
        return PatchOpsResult::Failure(found.Error());
    }

    if (!found.Value()) {
        // 꺼진 패치는 붙지 않은 것보다 먼저 알린다(UE와 같은 순서).
        auto enabled = world.With<TerrainTexturePatch>(
            patch, [](TerrainTexturePatch& value) noexcept { return value.IsPatchEnabled(); });
        return enabled ? PatchOpsRefuse(enabled.Value() ? TerrainTexturePatchRefusal::NotBound
                                                        : TerrainTexturePatchRefusal::Disabled)
                       : PatchOpsResult::Failure(enabled.Error());
    }

    terrain = *found.Value();
    if (auto read = PatchOpsReadTarget(world, patch, terrain, out); !read) {
        return PatchOpsResult::Failure(read.Error());
    }

    if (!out.isEnabled) {
        return PatchOpsRefuse(TerrainTexturePatchRefusal::Disabled);
    }

    auto problem = TerrainPatchBinding::Check(world, patch);
    if (!problem) {
        return PatchOpsResult::Failure(problem.Error());
    }

    if (IsTerrainPatchBindingProblem(problem.Value())) {
        return PatchOpsRefuse(TerrainTexturePatchRefusal::NotBound);
    }

    return PatchOpsRefuse(out.hasSize ? TerrainTexturePatchRefusal::None
                                      : TerrainTexturePatchRefusal::ZeroSize);
}

// 담은 뒤에 줄인 해상도와 지형 밖의 texel 수를 알린다.
void PatchOpsReportTaken(World& world, ObjectHandle patch, const PatchOpsTarget& target,
                         usize count) noexcept {
    if (target.size != target.wantedSize) {
        Log::Warning(LogTerrainTools,
                     "The data of terrain patch '{Patch}' is limited to {Width} x {Height} texels: "
                     "{WantedX} x {WantedY} were wanted",
                     TerrainWorldObjectName(world, patch).View(), target.size.x, target.size.y,
                     target.wantedSize.x, target.wantedSize.y);
    }

    if (count > 0) {
        Log::Warning(LogTerrainTools,
                     "{Count} texels of terrain patch '{Patch}' lie outside the terrain and take "
                     "the values of its nearest edge",
                     count, TerrainWorldObjectName(world, patch).View());
    }
}

// items의 필드를 write(TerrainTexturePatch&)로 한 번에 고친다.
template <class Write>
Result<void> PatchOpsEdit(World& world, ObjectHandle patch, const TerrainPatchEditItems& items,
                          Write& write) noexcept {
    struct Context {
        World& world;
        Write& write;
    };

    Context context{world, write};
    const auto writeOne = [](void* user, ObjectHandle object, uint32 objectIndex) noexcept {
        (void)objectIndex;
        const Context& used = *static_cast<const Context*>(user);
        auto written = used.world.template With<TerrainTexturePatch>(
            object, [&](TerrainTexturePatch& value) noexcept { return used.write(value); });
        return written ? EditWrite{EditWriteState::Written, true, ErrorCode::None}
                       : EditWrite{EditWriteState::Partial, true, written.Error()};
    };
    const EditRequest request{Span<const ObjectHandle>(&patch, 1), items.View(), EditOrigin::Tool};
    auto edited = EditObjects(world.Objects(), world.Access(), request, writeOne, &context);
    if (!edited) {
        return Result<void>::Failure(edited.Error());
    }

    if (edited.Value().written == 1) {
        return Result<void>::Success();
    }

    const ErrorCode error = edited.Value().firstError;
    return Result<void>::Failure(error == ErrorCode::None ? ErrorCode::InvalidArgument : error);
}

// 처음 실패한 것을 돌려준다.
Result<void> PatchOpsFirst(Result<void>&& first, Result<void>&& second) noexcept {
    return first ? Move(second) : Move(first);
}

// 읽은 높이를 이 패치가 섞을 때 그 높이가 되는 값으로 바꾼다.
Result<SharedPtr<const TerrainPatchData>> PatchOpsStoreHeights(const PatchOpsTarget& target,
                                                               Span<const float> heights,
                                                               usize& clippedCount) noexcept {
    using DataResult = Result<SharedPtr<const TerrainPatchData>>;
    Array<uint16> stored(TerrainAllocator());
    if (auto resized = stored.TryResize(heights.Size()); !resized) {
        return DataResult::Failure(resized.Error());
    }

    clippedCount = 0;
    for (usize texel = 0; texel < heights.Size(); ++texel) {
        const double value =
            TerrainHeightCodec::MidValue +
            (static_cast<double>(heights[texel]) - TerrainHeightCodec::MidValue - target.offset) /
                target.scale;
        const double rounded = TerrainPatchHeightRounding::Stored(value, target.scale);
        stored[texel] = TerrainPatchHeightRounding::Clip(rounded);
        clippedCount += rounded == static_cast<double>(stored[texel]) ? 0 : 1;
    }

    return TerrainPatchData::MakeHeights(target.size, Move(stored));
}

// 지형의 칠 layer 가운데 정의 에셋이 있는 것과 구멍이다.
Result<Array<PatchOpsPaintLayer>> PatchOpsListLayers(World& world, ObjectHandle patch,
                                                     const Guid& terrainGuid) noexcept {
    using ListResult = Result<Array<PatchOpsPaintLayer>>;
    // 이미 구멍을 뚫는 패치면 구멍이 없는 것도 담아야 옛 구멍이 남지 않는다.
    auto editsHole =
        world.With<TerrainTexturePatch>(patch, [](TerrainTexturePatch& value) noexcept {
            bool edits = false;
            for (const TerrainWeightPatch& weight : value.WeightPatches()) {
                edits = edits || weight.editVisibility;
            }

            return edits;
        });
    if (!editsHole) {
        return ListResult::Failure(editsHole.Error());
    }

    auto* const subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    const TerrainInfo* const info =
        subsystem != nullptr ? subsystem->FindInfo(terrainGuid) : nullptr;
    if (info == nullptr) {
        return ListResult::Failure(ErrorCode::NotFound);
    }

    Array<PatchOpsPaintLayer> layers(TerrainAllocator());
    bool hasHole = false;
    for (usize index = 0; index < info->LayerCount(); ++index) {
        const TerrainInfoLayer& layer = info->LayerAt(index);
        if (layer.layerInfo.IsNull()) {
            continue;
        }

        hasHole = hasHole || layer.layerInfo == EngineTerrainHoleLayerId;
        PatchOpsPaintLayer listed;
        listed.name = layer.layerName;
        listed.layerInfo = layer.layerInfo;
        if (auto added = layers.TryPushBack(Move(listed)); !added) {
            return ListResult::Failure(added.Error());
        }
    }

    if (!hasHole) {
        PatchOpsPaintLayer hole;
        hole.layerInfo = EngineTerrainHoleLayerId;
        hole.isOptional = !editsHole.Value();
        if (auto added = layers.TryPushBack(Move(hole)); !added) {
            return ListResult::Failure(added.Error());
        }
    }

    return ListResult::Success(Move(layers));
}

// 읽은 weight를 layer마다 내부 데이터로 만든다.
Result<void> PatchOpsStoreWeights(IntVec2 size, TerrainPatchBase& base,
                                  Array<PatchOpsPaintLayer>& layers) noexcept {
    for (usize index = 0; index < layers.Size(); ++index) {
        bool isPainted = false;
        for (const uint8 weight : base.weights[index]) {
            isPainted = isPainted || weight != 0;
        }

        if (layers[index].isOptional && !isPainted) {
            continue;
        }

        auto made = TerrainPatchData::MakeWeights(size, Move(base.weights[index]));
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        layers[index].data = Move(made.Value());
    }

    return Result<void>::Success();
}

// weight가 layer의 것인지다.
bool PatchOpsPaints(const TerrainWeightPatch& weight, const PatchOpsPaintLayer& layer) noexcept {
    const bool isHole = layer.layerInfo == EngineTerrainHoleLayerId;
    return isHole ? weight.editVisibility
                  : !weight.editVisibility && weight.layerName == layer.name;
}

// weight가 데이터 data를 그대로 칠하게 한다. shared는 패치 전체의 섞기다.
void PatchOpsRewrite(const Guid& data, TerrainPatchBlendMode shared,
                     TerrainWeightPatch& weight) noexcept {
    weight.source = TerrainPatchSourceKind::Internal;
    weight.data = data;
    weight.texture = SoftObjectRef<Texture2D>(TerrainAllocator());
    weight.transform = TerrainPatchTextureTransform{};
    weight.overrideAlpha = false;
    weight.alpha.source = TerrainPatchAlphaSourceKind::None;
    weight.alpha.data = Guid{};
    weight.alpha.texture = SoftObjectRef<Texture2D>(TerrainAllocator());
    weight.overrideBlendMode = shared != TerrainPatchBlendMode::AlphaBlend;
    weight.blendMode = TerrainPatchBlendMode::AlphaBlend;
}

// layers의 데이터를 넣은 weight 패치 목록을 만든다. 텍스처 에셋을 쓰는 것은 두고 알린다.
// isAnyTaken은 하나라도 데이터를 넣었는지다.
Result<Array<TerrainWeightPatch>> PatchOpsMakeWeightPatches(World& world,
                                                            const TerrainTexturePatch& patch,
                                                            Span<const PatchOpsPaintLayer> layers,
                                                            bool& isAnyTaken) noexcept {
    using ListResult = Result<Array<TerrainWeightPatch>>;
    isAnyTaken = false;
    Array<TerrainWeightPatch> list(TerrainAllocator());
    for (const TerrainWeightPatch& weight : patch.WeightPatches()) {
        TerrainWeightPatch copy(TerrainAllocator());
        if (auto copied = detail::TryCopyValue(copy, weight, TerrainAllocator()); !copied) {
            return ListResult::Failure(copied.Error());
        }

        if (auto added = list.TryPushBack(Move(copy)); !added) {
            return ListResult::Failure(added.Error());
        }
    }

    for (const PatchOpsPaintLayer& layer : layers) {
        if (!layer.data) {
            continue;
        }

        bool isListed = false;
        for (TerrainWeightPatch& weight : list) {
            if (!PatchOpsPaints(weight, layer)) {
                continue;
            }

            isListed = true;
            if (weight.source != TerrainPatchSourceKind::TextureAsset) {
                isAnyTaken = true;
                PatchOpsRewrite(layer.data->Id(), patch.WeightBlendMode(), weight);
                continue;
            }

            NameLease holder;
            Log::Warning(LogTerrainTools,
                         "The weight patch for layer '{Layer}' keeps its texture asset: only "
                         "patches with internal data can be reinitialized",
                         TerrainLayerOpsNameText(world, layer.name, holder));
        }

        if (isListed) {
            continue;
        }

        isAnyTaken = true;
        TerrainWeightPatch made(TerrainAllocator());
        made.layerName = layer.name;
        made.editVisibility = layer.layerInfo == EngineTerrainHoleLayerId;
        PatchOpsRewrite(layer.data->Id(), patch.WeightBlendMode(), made);
        if (auto added = list.TryPushBack(Move(made)); !added) {
            return ListResult::Failure(added.Error());
        }
    }

    return ListResult::Success(Move(list));
}

// 크기 extent(world cm)를 칸 quad의 정수로 맞춘 칸 수다. 적어도 하나다.
int32 PatchOpsQuads(double extent, double quad) noexcept {
    constexpr double Largest = 1.0e6;
    return static_cast<int32>(
        math::Clamp(math::Floor(math::Abs(extent / quad) + 0.5), 1.0, Largest));
}

// 칸 수가 홀수면 칸의 가운데로, 짝수면 정점으로 맞춘다.
double PatchOpsSnapCenter(double vertex, int32 quads) noexcept {
    const double half = (quads % 2) != 0 ? 0.5 : 0.0;
    return math::Floor(vertex - half + 0.5) + half;
}

} // namespace

Result<TerrainTexturePatchRefusal>
TerrainTexturePatchOps::ReinitializeHeight(World& world, ObjectHandle patch,
                                           TerrainPaintLayerSource& paintLayers) noexcept {
    constexpr StringView Operation("take the heights of the terrain");
    PatchOpsTerrain terrain;
    PatchOpsTarget target;
    auto refusal = PatchOpsPrepare(world, patch, terrain, target);
    if (!refusal) {
        return PatchOpsFail(world, patch, Operation, refusal.Error());
    }

    if (refusal.Value() != TerrainTexturePatchRefusal::None) {
        return refusal;
    }

    if (target.usesHeightAsset) {
        return PatchOpsRefuse(TerrainTexturePatchRefusal::TextureAsset);
    }

    if (target.scale == 0.0) {
        return PatchOpsRefuse(TerrainTexturePatchRefusal::ZeroSize);
    }

    const TerrainPatchBaseRequest request{target.place, target.uv, target.size, true, {}};
    auto base = ReadTerrainPatchBase(world, terrain.terrainGuid, request, paintLayers);
    if (!base) {
        return PatchOpsFail(world, patch, Operation, base.Error());
    }

    usize clippedCount = 0;
    auto data = PatchOpsStoreHeights(target, base.Value().heights.View(), clippedCount);
    if (!data) {
        return PatchOpsFail(world, patch, Operation, data.Error());
    }

    TerrainPatchEditItems items;
    bool isKnown = true;
    for (const StringView name :
         {StringView("heightSource"), StringView("heightTexture"), StringView("heightData"),
          StringView("heightAlpha"), StringView("heightTransform"), StringView("blendMode")}) {
        isKnown = items.Add<TerrainTexturePatch>(name) && isKnown;
    }

    auto write = [&](TerrainTexturePatch& value) noexcept -> Result<void> {
        auto id = value.AddData(data.Value());
        if (!id) {
            return Result<void>::Failure(id.Error());
        }

        TerrainPatchAlphaSettings alpha(TerrainAllocator());
        alpha.channel = value.HeightAlpha().channel;
        return PatchOpsFirst(
            PatchOpsFirst(value.SetHeightData(id.Value()), value.SetHeightAlpha(alpha)),
            PatchOpsFirst(value.SetHeightTransform(TerrainPatchTextureTransform{}),
                          value.SetBlendMode(TerrainPatchBlendMode::AlphaBlend)));
    };
    if (auto edited = isKnown ? PatchOpsEdit(world, patch, items, write)
                              : Result<void>::Failure(ErrorCode::InvalidArgument);
        !edited) {
        return PatchOpsFail(world, patch, Operation, edited.Error());
    }

    PatchOpsReportTaken(world, patch, target, base.Value().outsideCount);
    if (clippedCount > 0) {
        Log::Warning(LogTerrainTools,
                     "{Count} heights of terrain patch '{Patch}' do not fit the height range "
                     "around its zero height and were clipped",
                     clippedCount, TerrainWorldObjectName(world, patch).View());
    }

    return PatchOpsRefuse(TerrainTexturePatchRefusal::None);
}

Result<TerrainTexturePatchRefusal>
TerrainTexturePatchOps::ReinitializeWeights(World& world, ObjectHandle patch,
                                            TerrainPaintLayerSource& paintLayers) noexcept {
    constexpr StringView Operation("take the weights of the terrain");
    PatchOpsTerrain terrain;
    PatchOpsTarget target;
    auto refusal = PatchOpsPrepare(world, patch, terrain, target);
    if (!refusal) {
        return PatchOpsFail(world, patch, Operation, refusal.Error());
    }

    if (refusal.Value() != TerrainTexturePatchRefusal::None) {
        return refusal;
    }

    auto layers = PatchOpsListLayers(world, patch, terrain.terrainGuid);
    if (!layers) {
        return PatchOpsFail(world, patch, Operation, layers.Error());
    }

    Array<AssetId> ids(TerrainAllocator());
    for (const PatchOpsPaintLayer& layer : layers.Value()) {
        if (auto added = ids.TryPushBack(layer.layerInfo); !added) {
            return PatchOpsFail(world, patch, Operation, added.Error());
        }
    }

    const TerrainPatchBaseRequest request{target.place, target.uv, target.size, false, ids.View()};
    auto base = ReadTerrainPatchBase(world, terrain.terrainGuid, request, paintLayers);
    if (!base) {
        return PatchOpsFail(world, patch, Operation, base.Error());
    }

    if (auto stored = PatchOpsStoreWeights(target.size, base.Value(), layers.Value()); !stored) {
        return PatchOpsFail(world, patch, Operation, stored.Error());
    }

    // 담을 자리가 없으면 편집을 열지 않는다(열면 바뀐 것 없는 undo가 남는다). 모두 텍스처 에셋을
    // 쓰면 그것들이 읽는 패치 전체의 alpha도 그대로 둔다.
    bool isAnyTaken = false;
    Array<TerrainWeightPatch> list(TerrainAllocator());
    const auto plan = [&](const TerrainTexturePatch& value) noexcept -> Result<void> {
        auto made = PatchOpsMakeWeightPatches(world, value, layers.Value().View(), isAnyTaken);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        list = Move(made.Value());
        return Result<void>::Success();
    };
    if (auto planned = world.With<TerrainTexturePatch>(patch, plan); !planned) {
        return PatchOpsFail(world, patch, Operation, planned.Error());
    }

    if (!isAnyTaken) {
        return PatchOpsRefuse(TerrainTexturePatchRefusal::NothingToStore);
    }

    TerrainPatchEditItems items;
    const bool hasPatches = items.Add<TerrainTexturePatch>("weightPatches");
    const bool isKnown = items.Add<TerrainTexturePatch>("weightAlpha") && hasPatches;
    auto write = [&](TerrainTexturePatch& value) noexcept -> Result<void> {
        for (const PatchOpsPaintLayer& layer : layers.Value()) {
            if (!layer.data) {
                continue;
            }

            if (auto id = value.AddData(layer.data); !id) {
                return Result<void>::Failure(id.Error());
            }
        }

        TerrainPatchAlphaSettings alpha(TerrainAllocator());
        alpha.channel = value.WeightAlpha().channel;
        return PatchOpsFirst(value.SetWeightPatches(list), value.SetWeightAlpha(alpha));
    };
    if (auto edited = isKnown ? PatchOpsEdit(world, patch, items, write)
                              : Result<void>::Failure(ErrorCode::InvalidArgument);
        !edited) {
        return PatchOpsFail(world, patch, Operation, edited.Error());
    }

    PatchOpsReportTaken(world, patch, target, base.Value().outsideCount);
    return PatchOpsRefuse(TerrainTexturePatchRefusal::None);
}

Result<TerrainTexturePatchRefusal>
TerrainTexturePatchOps::SnapToTerrain(World& world, ObjectHandle patch) noexcept {
    constexpr StringView Operation("snap to the terrain");
    auto terrain = PatchOpsFindTerrain(world, patch);
    if (!terrain) {
        return PatchOpsFail(world, patch, Operation, terrain.Error());
    }

    if (!terrain.Value()) {
        return PatchOpsRefuse(TerrainTexturePatchRefusal::NotBound);
    }

    const Transform& frame = terrain.Value()->frame;
    Vec2d coverage;
    Transform relative;
    bool hasSize = false;
    auto read = world.With<TerrainTexturePatch>(
        patch, [&](TerrainTexturePatch& value) noexcept -> Result<void> {
            hasSize = PatchOpsHasSize(value, frame);
            if (!hasSize) {
                return Result<void>::Success();
            }

            const auto ground = Rotator<double>::TryFromQuaternion(frame.rotation);
            const auto own = Rotator<double>::TryFromQuaternion(value.WorldQuaternion());
            const auto center = frame.TryInverseTransformPoint(value.WorldLocation());
            if (!ground || !own || !center) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            constexpr double QuarterTurn = 90.0;
            const double turns =
                math::Floor((own.Value().yaw - ground.Value().yaw) / QuarterTurn + 0.5);
            const bool isSideways = (static_cast<int32>(turns) % 2) != 0;
            const Vec2d quad = isSideways ? Vec2d(frame.scale.y, frame.scale.x)
                                          : Vec2d(frame.scale.x, frame.scale.y);
            const Vec3d scale = value.WorldScale3D();
            const Vec2d& old = value.UnscaledCoverage();
            // 패치의 X와 Y가 덮는 칸 수다.
            const IntVec2 quads(PatchOpsQuads(old.x * scale.x, quad.x),
                                PatchOpsQuads(old.y * scale.y, quad.y));
            coverage = Vec2d(static_cast<double>(quads.x) * math::Abs(quad.x / scale.x),
                             static_cast<double>(quads.y) * math::Abs(quad.y / scale.y));
            const Vec3d snapped(
                PatchOpsSnapCenter(center.Value().x, isSideways ? quads.y : quads.x),
                PatchOpsSnapCenter(center.Value().y, isSideways ? quads.x : quads.y),
                center.Value().z);
            const Rotator<double> rotation(ground.Value().pitch,
                                           ground.Value().yaw + turns * QuarterTurn,
                                           ground.Value().roll);
            auto made = value.TryRelativeTransformForWorld(frame.TransformPoint(snapped),
                                                           rotation.ToQuaternion());
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            relative = made.Value();
            return Result<void>::Success();
        });
    if (!read) {
        return PatchOpsFail(world, patch, Operation, read.Error());
    }

    if (!hasSize) {
        return PatchOpsRefuse(TerrainTexturePatchRefusal::ZeroSize);
    }

    TerrainPatchEditItems items;
    const bool hasCoverage = items.Add<TerrainTexturePatch>("unscaledCoverage");
    const bool isKnown = items.Add<SceneComponent>("relativeTransform") && hasCoverage;
    auto write = [&](TerrainTexturePatch& value) noexcept {
        return PatchOpsFirst(value.SetUnscaledCoverage(coverage),
                             value.SetRelativeTransform(relative));
    };
    auto edited = isKnown ? PatchOpsEdit(world, patch, items, write)
                          : Result<void>::Failure(ErrorCode::InvalidArgument);
    return edited ? PatchOpsRefuse(TerrainTexturePatchRefusal::None)
                  : PatchOpsFail(world, patch, Operation, edited.Error());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
