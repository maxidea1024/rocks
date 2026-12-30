// 스크립트 brush의 단 하나 돌리기: 입력 만들기와 결과 넣기(Docs/Design/Terrain 18.6절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../World/TerrainEditLayerMerge.h"
#include "TerrainBrushPaintLayers.h"

#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Text/NamePool.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <Terrain/Brushes/TerrainBrush.generated.h>
#include <Terrain/Brushes/TerrainBrush.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Components/TerrainComponent.h>
#include <Terrain/Edit/TerrainBrushStageData.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/TerrainHeightCodec.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Edit/TerrainCombinedEnd.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/ScriptBrush/TerrainBrushStage.h>
#include <TerrainTools/ScriptBrush/TerrainBrushStageResult.h>
#include <TerrainTools/ScriptBrush/TerrainBrushStageRun.h>
#include <TerrainTools/ScriptBrush/TerrainBrushStageState.h>
#include <TerrainTools/World/TerrainPaintLayerSource.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <World/World.h>

namespace rocks {

namespace {

// 칠 layer가 지형에서 불리는 이름이다. 지형에 없으면 None이다.
Name BrushRunLayerName(const TerrainInfo& info, const AssetId& layerInfo) noexcept {
    for (usize index = 0; index < info.LayerCount(); ++index) {
        if (info.LayerAt(index).layerInfo == layerInfo) {
            return info.LayerAt(index).layerName;
        }
    }

    return {};
}

// brush가 target을 바꾸는지다.
bool BrushRunPaints(World& world, const TerrainInfo& info, const TerrainBrush& brush,
                    const TerrainBrushRunTarget& target) noexcept {
    if (target.kind == TerrainBrushTarget::Height) {
        return brush.AffectsHeight();
    }

    if (target.kind == TerrainBrushTarget::Visibility && brush.AffectsVisibility()) {
        return true;
    }

    for (usize index = 0; brush.AffectsWeights() && index < brush.AffectedLayers().Size();
         ++index) {
        if (FindTerrainBrushPaintLayer(world, info, brush.AffectedLayers()[index].View()) ==
            target.layerInfo) {
            return true;
        }
    }

    return false;
}

Result<void> BrushRunZeroPlane(usize count, Array<uint8>& out) noexcept {
    if (auto resized = out.TryResize(count); !resized) {
        return resized;
    }

    for (uint8& value : out) {
        value = 0;
    }

    return Result<void>::Success();
}

} // namespace

Result<void> TerrainBrushStageRun::ReadPlace(World& world) noexcept {
    auto* const subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    const TerrainInfo* const info =
        subsystem != nullptr ? subsystem->FindInfo(terrainGuid_) : nullptr;
    const Optional<Transform> frame =
        info != nullptr ? subsystem->TerrainToWorld(terrainGuid_) : Optional<Transform>();
    IntVec2 minimum;
    IntVec2 maximum;
    if (!frame.HasValue() || !info->ComponentBounds(minimum, maximum)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const double scale = frame->scale.z < 0.0 ? -frame->scale.z : frame->scale.z;
    if (scale == 0.0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const int32 quads = info->ComponentSizeQuads();
    side_ = static_cast<usize>(quads) + 1;
    heightUnit_ = scale * static_cast<double>(TerrainHeightCodec::HeightScale);
    origin_ = IntVec2{minimum.x * quads, minimum.y * quads};
    area_.sizeX = (maximum.x - minimum.x + 1) * quads + 1;
    area_.sizeY = (maximum.y - minimum.y + 1) * quads + 1;
    area_.toWorld = *frame;
    area_.toWorld.translation = frame->TransformPoint(
        Vec3d(static_cast<double>(origin_.x), static_cast<double>(origin_.y), 0.0));
    return Result<void>::Success();
}

Result<void> TerrainBrushStageRun::AddTargets(World& world,
                                              const TerrainBrushStage& stage) noexcept {
    auto* const subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    const TerrainInfo* const info =
        subsystem != nullptr ? subsystem->FindInfo(terrainGuid_) : nullptr;
    NamePool* const names = world.Objects().Names();
    if (info == nullptr || names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (HasTerrainMergeKind(kinds_, TerrainMergeKind::Heightmap)) {
        if (auto added = targets_.TryPushBack(TerrainBrushRunTarget{}); !added) {
            return added;
        }
    }

    for (usize index = 0; HasTerrainMergeKind(kinds_, TerrainMergeKind::Weightmap) &&
                          index < stage.paintLayers.Size();
         ++index) {
        TerrainBrushRunTarget target;
        target.layerInfo = stage.paintLayers[index];
        target.kind = target.layerInfo == EngineTerrainHoleLayerId ? TerrainBrushTarget::Visibility
                                                                   : TerrainBrushTarget::Weight;
        if (target.kind == TerrainBrushTarget::Weight) {
            auto name = names->Acquire(BrushRunLayerName(*info, target.layerInfo));
            if (!name) {
                return Result<void>::Failure(name.Error());
            }

            if (auto text = target.layerName.TryAssign(name.Value().View()); !text) {
                return text;
            }
        }

        if (auto added = targets_.TryPushBack(Move(target)); !added) {
            return added;
        }
    }

    for (const ObjectHandle brush : stage.brushes) {
        ErrorCode failure = ErrorCode::None;
        auto read = world.With<TerrainBrush>(brush, [&](TerrainBrush& value) noexcept {
            for (TerrainBrushRunTarget& target : targets_) {
                if (!BrushRunPaints(world, *info, value, target)) {
                    continue;
                }

                if (auto added = target.brushes.TryPushBack(brush); !added) {
                    failure = added.Error();
                }
            }
        });
        if (!read || failure != ErrorCode::None) {
            return Result<void>::Failure(!read ? read.Error() : failure);
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainBrushStageRun::ReadInputs(const TerrainWorldEdit& edit, World& world,
                                              TerrainPaintLayerSource& paintLayers) noexcept {
    auto* const subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    const TerrainInfo* const info =
        subsystem != nullptr ? subsystem->FindInfo(terrainGuid_) : nullptr;
    if (info == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Array<usize> layers(TerrainAllocator());
    bool isFound = false;
    for (usize index = 0; !isFound && index < edit.LayerCount(); ++index) {
        if (auto added = layers.TryPushBack(index); !added) {
            return added;
        }

        isFound = edit.LayerAt(index).state.layerGuid == layer_;
    }

    if (!isFound) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Array<IntVec2> keys(TerrainAllocator());
    for (usize index = 0; index < edit.ComponentCount(); ++index) {
        if (auto added = keys.TryPushBack(edit.ComponentKey(index)); !added) {
            return added;
        }
    }

    const bool readsHeights = HasTerrainMergeKind(kinds_, TerrainMergeKind::Heightmap);
    const bool readsWeights = HasTerrainMergeKind(kinds_, TerrainMergeKind::Weightmap);
    auto patches = edit.PatchesBelow(layers.Size());
    auto stages = edit.BrushStages();
    if (!patches || !stages) {
        return Result<void>::Failure(!patches ? patches.Error() : stages.Error());
    }

    constexpr TerrainMergeKind Both[] = {TerrainMergeKind::Heightmap, TerrainMergeKind::Weightmap};
    for (const TerrainMergeKind kind : Both) {
        if (!HasTerrainMergeKind(kinds_, kind)) {
            continue;
        }

        if (auto loaded = edit.LoadPatchImages(layers.Size(), keys.View(), kind); !loaded) {
            return loaded;
        }
    }

    const int32 quads = edit.ComponentSizeQuads();
    const usize vertices = side_ * side_;
    TerrainEditLayerMerge merge(*info, edit, patches.Value(), stages.Value());
    for (usize index = 0; index < edit.ComponentCount(); ++index) {
        Component component;
        component.object = edit.ComponentAt(index);
        component.first =
            IntVec2{keys[index].x * quads - origin_.x, keys[index].y * quads - origin_.y};
        if (const ErrorCode begun =
                merge.Begin(index, layers.View(), false, TerrainCombinedEnd::LayerData);
            begun != ErrorCode::None) {
            return Result<void>::Failure(begun);
        }

        if (readsHeights) {
            if (const ErrorCode merged = merge.MergeHeights(component.inputHeights);
                merged != ErrorCode::None) {
                return Result<void>::Failure(merged);
            }
        }

        if (readsWeights) {
            if (const ErrorCode merged =
                    merge.MergeWeights(TerrainEditLayerMergeOutput::Unfinished, paintLayers);
                merged != ErrorCode::None) {
                return Result<void>::Failure(merged);
            }
        }

        for (const TerrainBrushRunTarget& target : targets_) {
            if (target.kind == TerrainBrushTarget::Height) {
                continue;
            }

            TerrainBrushStagePaintResult result;
            result.layerInfo = target.layerInfo;
            if (auto made = BrushRunZeroPlane(vertices, result.input); !made) {
                return made;
            }

            for (usize paint = 0; paint < merge.PaintLayers().Size(); ++paint) {
                if (merge.PaintLayers()[paint] == target.layerInfo) {
                    platform::MemoryCopy(result.input.Data(), merge.Weights(paint).Data(),
                                         vertices);
                }
            }

            if (auto added = component.weights.TryPushBack(Move(result)); !added) {
                return added;
            }
        }

        if (auto added = components_.TryPushBack(Move(component)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<TerrainBrushStageRun>
TerrainBrushStageRun::Make(World& world, const Guid& terrainGuid, const TerrainBrushStage& stage,
                           TerrainMergeKind kinds, TerrainPaintLayerSource& paintLayers) noexcept {
    using RunResult = Result<TerrainBrushStageRun>;
    TerrainBrushStageRun run;
    run.terrainGuid_ = terrainGuid;
    run.layer_ = stage.layer;
    if (stage.changesHeights && HasTerrainMergeKind(kinds, TerrainMergeKind::Heightmap)) {
        run.kinds_ = run.kinds_ | TerrainMergeKind::Heightmap;
    }

    if (!stage.paintLayers.IsEmpty() && HasTerrainMergeKind(kinds, TerrainMergeKind::Weightmap)) {
        run.kinds_ = run.kinds_ | TerrainMergeKind::Weightmap;
    }

    if (run.kinds_ == TerrainMergeKind::None) {
        return RunResult::Failure(ErrorCode::InvalidArgument);
    }

    // 묶음 열기가 사라진 component를 정리하므로 자리는 그 뒤에 읽는다.
    TerrainDiscardChangeSink sink;
    auto edit = TerrainWorldEdit::Open(world, terrainGuid, sink);
    if (!edit) {
        return RunResult::Failure(edit.Error());
    }

    if (auto placed = run.ReadPlace(world); !placed) {
        return RunResult::Failure(placed.Error());
    }

    if (auto added = run.AddTargets(world, stage); !added) {
        return RunResult::Failure(added.Error());
    }

    if (auto read = run.ReadInputs(edit.Value(), world, paintLayers); !read) {
        return RunResult::Failure(read.Error());
    }

    return RunResult::Success(Move(run));
}

usize TerrainBrushStageRun::TexelBytes(usize target) const noexcept {
    return targets_[target].kind == TerrainBrushTarget::Height ? sizeof(float) : sizeof(uint8);
}

usize TerrainBrushStageRun::ImageBytes(usize target) const noexcept {
    return static_cast<usize>(area_.sizeX) * static_cast<usize>(area_.sizeY) * TexelBytes(target);
}

usize TerrainBrushStageRun::RowStart(const Component& component, usize row) const noexcept {
    return (static_cast<usize>(component.first.y) + row) * static_cast<usize>(area_.sizeX) +
           static_cast<usize>(component.first.x);
}

usize TerrainBrushStageRun::PaintIndex(usize target) const noexcept {
    return targets_[0].kind == TerrainBrushTarget::Height ? target - 1 : target;
}

Result<void> TerrainBrushStageRun::FillInput(usize target, Span<uint8> pixels) const noexcept {
    if (target >= targets_.Size() || pixels.Size() != ImageBytes(target)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 빈 칸은 높이 0 cm이고 weight 0이다. 둘 다 0 byte다.
    platform::MemorySet(pixels.Data(), 0, pixels.Size());
    const bool isHeight = targets_[target].kind == TerrainBrushTarget::Height;
    for (const Component& component : components_) {
        for (usize row = 0; row < side_; ++row) {
            const usize start = RowStart(component, row);
            if (!isHeight) {
                platform::MemoryCopy(
                    pixels.Data() + start,
                    component.weights[PaintIndex(target)].input.Data() + row * side_, side_);
                continue;
            }

            for (usize column = 0; column < side_; ++column) {
                const int32 value =
                    static_cast<int32>(component.inputHeights[row * side_ + column]) -
                    static_cast<int32>(TerrainHeightCodec::DefaultHeight);
                const float height = static_cast<float>(static_cast<double>(value) * heightUnit_);
                platform::MemoryCopy(pixels.Data() + (start + column) * sizeof(float), &height,
                                     sizeof(float));
            }
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainBrushStageRun::TakeOutput(usize target, Span<const uint8> pixels) noexcept {
    if (target >= targets_.Size() || pixels.Size() != ImageBytes(target)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const bool isHeight = targets_[target].kind == TerrainBrushTarget::Height;
    const usize vertices = side_ * side_;
    for (Component& component : components_) {
        Array<uint16> heights(TerrainAllocator());
        Array<uint8> weights(TerrainAllocator());
        if (auto resized = isHeight ? heights.TryResize(vertices) : weights.TryResize(vertices);
            !resized) {
            return resized;
        }

        for (usize row = 0; row < side_; ++row) {
            const usize start = RowStart(component, row);
            if (!isHeight) {
                platform::MemoryCopy(weights.Data() + row * side_, pixels.Data() + start, side_);
                continue;
            }

            for (usize column = 0; column < side_; ++column) {
                float height = 0.0f;
                platform::MemoryCopy(&height, pixels.Data() + (start + column) * sizeof(float),
                                     sizeof(float));
                if (!platform::PlatformMath::IsFinite(height)) {
                    return Result<void>::Failure(ErrorCode::CorruptData);
                }

                const double value =
                    platform::PlatformMath::Floor(static_cast<double>(height) / heightUnit_ + 0.5) +
                    static_cast<double>(TerrainHeightCodec::DefaultHeight);
                heights[row * side_ + column] = static_cast<uint16>(
                    math::Clamp(value, 0.0, static_cast<double>(TerrainHeightCodec::MaxValue)));
            }
        }

        if (isHeight) {
            component.heights = Move(heights);
        } else {
            component.weights[PaintIndex(target)].output = Move(weights);
        }
    }

    return Result<void>::Success();
}

Result<usize> TerrainBrushStageRun::Store(World& world,
                                          const TerrainBrushStageState& state) noexcept {
    using StoreResult = Result<usize>;
    const bool hasHeights = HasTerrainMergeKind(kinds_, TerrainMergeKind::Heightmap);
    const bool hasWeights = HasTerrainMergeKind(kinds_, TerrainMergeKind::Weightmap);
    const usize vertices = side_ * side_;
    for (const Component& component : components_) {
        bool isWhole = !hasHeights || component.heights.Size() == vertices;
        for (const TerrainBrushStagePaintResult& result : component.weights) {
            isWhole = isWhole && result.output.Size() == vertices;
        }

        if (!isWhole) {
            return StoreResult::Failure(ErrorCode::InvalidArgument);
        }
    }

    auto* const subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    const TerrainInfo* const info =
        subsystem != nullptr ? subsystem->FindInfo(terrainGuid_) : nullptr;
    if (info == nullptr) {
        return StoreResult::Failure(ErrorCode::NotFound);
    }

    usize merges = 0;
    for (Component& component : components_) {
        const Optional<IntVec2> key = info->ComponentKey(component.object);
        if (!key.HasValue()) {
            continue;
        }

        TerrainMergeKind changed = TerrainMergeKind::None;
        // 행이 없었거나 다른 상태의 결과였다.
        bool isNew = true;
        ErrorCode failure = ErrorCode::None;
        auto stored =
            world.With<TerrainComponent>(component.object, [&](TerrainComponent& value) noexcept {
                TerrainComponentEditData* const data = value.EditData();
                if (data == nullptr || data->VertexCount() != vertices) {
                    return;
                }

                Array<TerrainBrushStageData>& rows = data->merged.brushStages;
                for (const TerrainBrushStageData& row : rows) {
                    if (row.layer != layer_) {
                        continue;
                    }

                    isNew = (hasHeights && row.heightState != state.heights) ||
                            (hasWeights && row.weightState != state.weights);
                }

                const auto keep = [&](TerrainMergeKind kind, Result<bool>&& result) noexcept {
                    if (!result) {
                        failure = result.Error();
                    } else if (result.Value()) {
                        changed = changed | kind;
                    }
                };
                if (hasHeights) {
                    keep(TerrainMergeKind::Heightmap,
                         StoreTerrainBrushHeights(rows, layer_, state.heights,
                                                  Move(component.inputHeights),
                                                  Move(component.heights)));
                }

                if (hasWeights && failure == ErrorCode::None) {
                    keep(TerrainMergeKind::Weightmap,
                         StoreTerrainBrushWeights(rows, layer_, state.weights,
                                                  Move(component.weights)));
                }
            });
        if (!stored) {
            return StoreResult::Failure(stored.Error());
        }

        if (isNew || changed != TerrainMergeKind::None) {
            if (auto noted = subsystem->NoteProxyModified(terrainGuid_, info->ComponentProxy(*key));
                !noted) {
                return StoreResult::Failure(noted.Error());
            }
        }

        if (changed != TerrainMergeKind::None) {
            if (auto requested = subsystem->RequestMerge(terrainGuid_, component.object, changed);
                !requested) {
                return StoreResult::Failure(requested.Error());
            }

            ++merges;
        }

        if (failure != ErrorCode::None) {
            return StoreResult::Failure(failure);
        }
    }

    return StoreResult::Success(merges);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
