// World 병합 처리: 예약 꺼내기·되돌리기, 높이·법선·bounds, 알림(Docs/Design/Terrain 2.7절 TN2d1
// 세부 — UE UpdateLayersContent, LandscapeEdit.cpp UpdateCachedBounds·UpdateMipToMipMaxDeltas).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Edit/TerrainEditDataInternal.h"
#include "../Patch/TerrainPatchInputs.h"
#include "../ScriptBrush/TerrainBrushStageInputs.h"
#include "../TerrainToolsLog.h"
#include "TerrainWorldMergeInputs.h"
#include "TerrainWorldMergeState.h"
#include "TerrainWorldNames.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Shapes.h>
#include <Core/Move.h>
#include <Object/TypeRegistry.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/TerrainHeightCodec.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainMergeBatch.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/Merge/TerrainHeightMergeLayer.h>
#include <TerrainTools/Merge/TerrainMerge.h>
#include <TerrainTools/Merge/TerrainNormalGrid.h>
#include <TerrainTools/RenderData/TerrainRenderData.h>
#include <TerrainTools/World/TerrainGroupNeighbors.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <TerrainTools/World/TerrainWorldMerge.h>
#include <World/World.h>

namespace rocks {

namespace {

// 법선을 다시 구하는 사각형은 component 정점 사각형을 이만큼 넓힌다(경계 정점과 이웃 쪽 첫 줄 —
// 그 정점의 삼각형이 바뀐 높이를 쓴다). 격자는 그 둘레 한 줄을 더 읽는다.
constexpr int32 TerrainWorldNormalMargin = 1;
constexpr int32 TerrainWorldNormalGridMargin = TerrainWorldNormalMargin + 1;

// bounds·LOD 오차 필드 이름이다(2.4절 규칙 7·8).
constexpr StringView TerrainWorldBoundsFields[] = {"cachedLocalBox", "mipToMipMaxDeltas"};

// 지형 정점 (x, y)를 가진 component가 있는지다(경계 정점은 두 칸이 가진다 — 5.3절 4 표본 유무).
bool TerrainWorldHasVertex(const TerrainInfo& info, int32 x, int32 y) noexcept {
    const int32 quads = info.ComponentSizeQuads();
    const int32 keyX = static_cast<int32>(TerrainEditFloorDiv(x, quads));
    const int32 keyY = static_cast<int32>(TerrainEditFloorDiv(y, quads));
    const int32 lastX = x == keyX * quads ? keyX - 1 : keyX;
    const int32 lastY = y == keyY * quads ? keyY - 1 : keyY;
    for (int32 cy = lastY; cy <= keyY; ++cy) {
        for (int32 cx = lastX; cx <= keyX; ++cx) {
            if (!info.FindComponent(IntVec2{cx, cy}).IsNull()) {
                return true;
            }
        }
    }

    return false;
}

// 처리하지 못한 예약을 되돌린다. 되돌리지 못하면 Error 로그를 남기고 false다(부르는 쪽이 남은
// 종류를 다른 곳에 두지 않으면 예약을 잃는다). 칸 테이블에서 이미 빠진 component(World API 밖
// 파괴 — 정리가 Warning을 남겼다)의 예약은 처리할 곳이 없어 버리고 true다.
bool TerrainWorldRequestAgain(TerrainWorldSubsystem& subsystem, const Guid& terrainGuid,
                              ObjectHandle component, TerrainMergeKind kind) noexcept {
    if (!component.IsNull()) {
        const TerrainInfo* info = subsystem.FindInfo(terrainGuid);
        if (info != nullptr && !info->ComponentKey(component).HasValue()) {
            return true;
        }
    }

    auto requested = component.IsNull() ? subsystem.RequestFullMerge(terrainGuid, kind)
                                        : subsystem.RequestMerge(terrainGuid, component, kind);
    if (!requested) {
        Log::Error(LogTerrainTools,
                   "Terrain {Terrain} merge request (component slot {Slot}, kind {Kind}) could "
                   "not be put back: {Error}",
                   terrainGuid, component.slot, static_cast<uint32>(kind),
                   ErrorCodeName(requested.Error()));
    }

    return requested.IsOk();
}

// 저장된 남은 병합을 꺼낸 component의 proxy를 재저장 목록에 넣는다. 병합한 결과가 저장되지 않으면
// 디스크에는 남은 병합이 그대로여서 쿠킹이 계속 거부한다. 실패는 Warning이고 병합은 계속한다.
void TerrainWorldNotePendingTaken(World& world, TerrainWorldSubsystem& subsystem,
                                  const Guid& terrainGuid, ObjectHandle component) noexcept {
    auto owner = world.With<TerrainComponent>(
        component, [](TerrainComponent& value) noexcept { return value.GetOwner(); });
    auto noted = owner ? subsystem.NoteProxyModified(terrainGuid, owner.Value())
                       : Result<void>::Failure(owner.Error());
    if (!noted) {
        Log::Warning(LogTerrainTools,
                     "Terrain {Terrain} finishes a saved merge of component slot {Slot}, but its "
                     "actor could not be marked for saving: {Error}",
                     terrainGuid, component.slot, ErrorCodeName(noted.Error()));
    }
}

// 묶음을 열지 못했을 때 꺼낸 예약을 그대로 되돌린다.
void TerrainWorldRestoreBatch(TerrainWorldSubsystem& subsystem, const Guid& terrainGuid,
                              const TerrainMergeBatch& batch) noexcept {
    if (batch.full != TerrainMergeKind::None) {
        (void)TerrainWorldRequestAgain(subsystem, terrainGuid, ObjectHandle{}, batch.full);
    }

    for (const TerrainMergeRequest& request : batch.components) {
        (void)TerrainWorldRequestAgain(subsystem, terrainGuid, request.component, request.kind);
    }
}

// bounds·LOD 오차 쓰기 하나다(묶음 component 번호와 새 값).
struct TerrainWorldBoundsValue {
    usize index = 0;
    Box<double> box{};
    Array<double> deltas{TerrainAllocator()};
};

// bounds 쓰기 EditObjects 콜백 상태다(errors는 objects 순서의 쓰기 실패).
struct TerrainWorldBoundsWrite {
    World* world = nullptr;
    Span<const TerrainWorldBoundsValue> values;
    Array<ErrorCode> errors{TerrainAllocator()};
};

bool TerrainWorldSameBox(const Box<double>& left, const Box<double>& right) noexcept {
    return left.min == right.min && left.max == right.max;
}

bool TerrainWorldSameDeltas(const Array<double>& left, Span<const double> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < right.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

bool TerrainWorldBoundsDiffer(void* user, ObjectHandle object, uint32 objectIndex) noexcept {
    const auto& write = *static_cast<const TerrainWorldBoundsWrite*>(user);
    const TerrainWorldBoundsValue& value = write.values[objectIndex];
    auto differs =
        write.world->With<TerrainComponent>(object, [&](TerrainComponent& component) noexcept {
            return !TerrainWorldSameBox(component.cachedLocalBox, value.box) ||
                   !TerrainWorldSameDeltas(component.mipToMipMaxDeltas, value.deltas.View());
        });
    // 판정할 수 없으면 참이다(쓰기가 그 오류를 낸다 — EditDiffersFunction 규칙).
    return !differs || differs.Value();
}

EditWrite TerrainWorldBoundsWriteOne(void* user, ObjectHandle object, uint32 objectIndex) noexcept {
    auto& write = *static_cast<TerrainWorldBoundsWrite*>(user);
    const TerrainWorldBoundsValue& value = write.values[objectIndex];
    auto written =
        write.world->With<TerrainComponent>(object, [&](TerrainComponent& component) noexcept {
            EditWrite result;
            if (!TerrainWorldSameDeltas(component.mipToMipMaxDeltas, value.deltas.View())) {
                if (auto resized = component.mipToMipMaxDeltas.TryResize(value.deltas.Size());
                    !resized) {
                    result.error = resized.Error();
                    return result;
                }

                for (usize index = 0; index < value.deltas.Size(); ++index) {
                    component.mipToMipMaxDeltas[index] = value.deltas[index];
                }

                result.changed = true;
            }

            if (!TerrainWorldSameBox(component.cachedLocalBox, value.box)) {
                component.cachedLocalBox = value.box;
                result.changed = true;
            }

            result.state = EditWriteState::Written;
            return result;
        });
    EditWrite result;
    if (!written) {
        result.error = written.Error();
    } else {
        result = written.Value();
    }

    write.errors[objectIndex] = result.error;
    return result;
}

} // namespace

usize TerrainWorldMergeIndexAt(const TerrainWorldMergeState& state, IntVec2 key) noexcept {
    const ObjectHandle component = state.info.FindComponent(key);
    return component.IsNull() ? state.entries.Size() : state.IndexOf(component);
}

Result<void> TerrainWorldMergeFieldItems(World& world, Span<const StringView> names,
                                         Array<PropertyPathBuffer>& paths,
                                         Array<EditItem>& items) noexcept {
    paths.Clear();
    items.Clear();
    auto lease = world.Objects().Types().Acquire(ObjectTypeIdOf<TerrainComponent>());
    if (!lease) {
        Log::Error(LogTerrainTools, "Terrain component type could not be acquired: {Error}",
                   ErrorCodeName(lease.Error()));
        return Result<void>::Failure(lease.Error());
    }

    if (auto resized = paths.TryResize(names.Size()); !resized) {
        return resized;
    }

    if (auto reserved = items.TryReserve(names.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < names.Size(); ++index) {
        if (auto parsed = ParsePropertyPath(lease.Value(), names[index], paths[index]); !parsed) {
            Log::Error(LogTerrainTools,
                       "Terrain component field '{Field}' could not be resolved: {Error}",
                       names[index], ErrorCodeName(parsed.Error()));
            return parsed;
        }

        (void)items.TryPushBack(EditItem{paths[index].View(), EditChangeKind::Committed});
    }

    return Result<void>::Success();
}

void TerrainWorldMergeLogFailure(const TerrainWorldMergeState& state, usize index, StringView stage,
                                 ErrorCode error) noexcept {
    const IntVec2 key = state.edit.ComponentKey(index);
    Log::Error(LogTerrainTools,
               "Terrain {Terrain} component '{Component}' at grid key ({X}, {Y}) was not merged "
               "({Stage}): {Error}",
               state.info.TerrainGuid(),
               TerrainWorldObjectName(state.world, state.edit.ComponentAt(index)).View(), key.x,
               key.y, stage, ErrorCodeName(error));
}

void TerrainWorldMergeHeights(TerrainWorldMergeState& state) noexcept {
    TerrainWorldEdit& edit = state.edit;
    Array<TerrainHeightMergeLayer> layers(TerrainAllocator());
    TerrainPatchInputs patches(state.patches);
    TerrainBrushStageInputs brushes(state.brushStages);
    // alpha 평면이 없는 비Additive layer가 읽는 alpha 0 평면이다(HeightAlphaInput — 처음 필요할 때
    // 만든다).
    Array<uint16> zeroAlpha(TerrainAllocator());
    for (usize index = 0; index < state.entries.Size(); ++index) {
        TerrainWorldMergeEntry& entry = state.entries[index];
        if (!HasTerrainMergeKind(entry.requested, TerrainMergeKind::Heightmap)) {
            continue;
        }

        TerrainComponentEditData& data = edit.EditData(index);
        layers.Clear();
        patches.Begin(edit.ComponentKey(index), data.VertexCount());
        brushes.Begin(data.merged.brushStages.View(), data.VertexCount());
        ErrorCode failure = ErrorCode::None;
        for (usize layerIndex = 0; layerIndex < edit.LayerCount(); ++layerIndex) {
            const TerrainWorldEditLayer& layer = edit.LayerAt(layerIndex);
            if (!layer.state.storesData) {
                if (auto added = patches.AddHeights(layer.state, layers); !added) {
                    failure = added.Error();
                    break;
                }

                continue;
            }

            const TerrainEditLayerData* layerData = nullptr;
            failure = TerrainWorldFindEntry(data, layer, layerData);
            if (failure != ErrorCode::None) {
                break;
            }

            auto input = TerrainWorldHeightInput(layer, *layerData, data.VertexCount(), zeroAlpha);
            if (!input) {
                failure = input.Error();
                break;
            }

            auto added = layers.TryPushBack(input.Value());
            if (added) {
                added = brushes.AddHeights(layer.state.layerGuid, layers);
            }

            if (!added) {
                failure = added.Error();
                break;
            }
        }

        Array<uint16> merged(TerrainAllocator());
        if (failure == ErrorCode::None) {
            if (auto resized = merged.TryResize(data.VertexCount()); !resized) {
                failure = resized.Error();
            } else if (auto blended = TerrainMerge::MergeHeights(layers.View(), merged.View());
                       !blended) {
                failure = blended.Error();
            }
        }

        if (patches.IsTextureMissing()) {
            entry.isBlocked = true;
            continue;
        }

        // 높이와 단의 행은 함께 바꾼다. merged를 다 만들었으므로 행의 평면을 더 읽지 않는다.
        if (failure == ErrorCode::None) {
            if (auto updated = state.brushStages->UpdateRows(
                    TerrainMergeKind::Heightmap, brushes.HeightUses(), data.merged.brushStages);
                !updated) {
                failure = updated.Error();
            }
        }

        if (failure != ErrorCode::None) {
            TerrainWorldMergeLogFailure(state, index, "heights", failure);
            state.Fail(failure);
            continue;
        }

        TerrainWorldMergeNoteHeights(state, index, data.merged.heights.View(), merged.View());
        data.merged.heights = Move(merged);
        entry.heightsMerged = true;
        ++state.outcome.heightComponents;
    }
}

void TerrainWorldMergeNormals(TerrainWorldMergeState& state) noexcept {
    TerrainWorldEdit& edit = state.edit;
    const int32 quads = state.info.ComponentSizeQuads();
    const int32 side = quads + 1 + 2 * TerrainWorldNormalGridMargin;
    const int32 inner = quads + 1 + 2 * TerrainWorldNormalMargin;
    const usize gridCount = static_cast<usize>(side) * static_cast<usize>(side);
    const usize innerCount = static_cast<usize>(inner) * static_cast<usize>(inner);
    auto frame = edit.Frame();
    Array<uint16> heights(TerrainAllocator());
    Array<uint8> valid(TerrainAllocator());
    Array<uint8> normalX(TerrainAllocator());
    Array<uint8> normalY(TerrainAllocator());
    ErrorCode shared = !frame ? frame.Error() : ErrorCode::None;
    if (shared == ErrorCode::None) {
        if (auto resized = heights.TryResize(gridCount); !resized) {
            shared = resized.Error();
        } else if (auto resizedValid = valid.TryResize(gridCount); !resizedValid) {
            shared = resizedValid.Error();
        } else if (auto resizedX = normalX.TryResize(innerCount); !resizedX) {
            shared = resizedX.Error();
        } else if (auto resizedY = normalY.TryResize(innerCount); !resizedY) {
            shared = resizedY.Error();
        }
    }

    for (usize index = 0; index < state.entries.Size(); ++index) {
        TerrainWorldMergeEntry& entry = state.entries[index];
        if (!entry.heightsMerged) {
            continue;
        }

        const IntVec2 key = edit.ComponentKey(index);
        const IntVec2 base{key.x * quads, key.y * quads};
        const TerrainVertexRect rect{
            IntVec2{base.x - TerrainWorldNormalMargin, base.y - TerrainWorldNormalMargin},
            IntVec2{base.x + quads + TerrainWorldNormalMargin,
                    base.y + quads + TerrainWorldNormalMargin}};
        const IntVec2 origin{base.x - TerrainWorldNormalGridMargin,
                             base.y - TerrainWorldNormalGridMargin};
        ErrorCode failure = shared;
        if (failure == ErrorCode::None) {
            for (usize vertex = 0; vertex < gridCount; ++vertex) {
                heights[vertex] = TerrainHeightCodec::DefaultHeight;
                const int32 x = origin.x + static_cast<int32>(vertex % static_cast<usize>(side));
                const int32 y = origin.y + static_cast<int32>(vertex / static_cast<usize>(side));
                valid[vertex] = TerrainWorldHasVertex(state.info, x, y) ? 1 : 0;
            }

            const TerrainVertexRect gridRect{origin,
                                             IntVec2{origin.x + side - 1, origin.y + side - 1}};
            TerrainNormalGrid grid;
            grid.width = side;
            grid.height = side;
            grid.originX = origin.x;
            grid.originY = origin.y;
            grid.heights = heights.View();
            grid.valid = valid.View();
            grid.scale = frame.Value().scale;
            if (auto read = edit.Data().ReadMergedHeights(gridRect, heights.View()); !read) {
                failure = read.Error();
            } else {
                TerrainWorldMergeFillGroup(state, key, origin, side, heights.View(), valid.View());
                if (auto computed = TerrainMerge::ComputeNormals(
                        grid, TerrainWorldNormalMargin, TerrainWorldNormalMargin, inner, inner,
                        normalX.View(), normalY.View());
                    !computed) {
                    failure = computed.Error();
                }
            }
        }

        if (failure != ErrorCode::None) {
            TerrainWorldMergeLogFailure(state, index, "normals", failure);
            state.Fail(failure);
            entry.heightsFailed = true;
            continue;
        }

        // 사각형은 이웃 칸의 첫 줄까지 닿는다(둘레 3×3 칸). 겹친 정점은 같은 값이 된다.
        for (int32 cy = key.y - 1; cy <= key.y + 1; ++cy) {
            for (int32 cx = key.x - 1; cx <= key.x + 1; ++cx) {
                const usize target = TerrainWorldMergeIndexAt(state, IntVec2{cx, cy});
                if (target == state.entries.Size()) {
                    continue;
                }

                const int32 minX = math::Max(rect.min.x, cx * quads);
                const int32 maxX = math::Min(rect.max.x, cx * quads + quads);
                const int32 minY = math::Max(rect.min.y, cy * quads);
                const int32 maxY = math::Min(rect.max.y, cy * quads + quads);
                if (minX > maxX || minY > maxY) {
                    continue;
                }

                // 값이 그대로인 이웃은 알리지 않는다(이웃의 렌더 자료를 다시 올리지 않게).
                bool changed = false;
                TerrainMergedData& merged = edit.EditData(target).merged;
                for (int32 y = minY; y <= maxY; ++y) {
                    for (int32 x = minX; x <= maxX; ++x) {
                        const usize from =
                            static_cast<usize>(y - rect.min.y) * static_cast<usize>(inner) +
                            static_cast<usize>(x - rect.min.x);
                        const usize to =
                            static_cast<usize>(y - cy * quads) * static_cast<usize>(quads + 1) +
                            static_cast<usize>(x - cx * quads);
                        changed = changed || merged.normalX[to] != normalX[from] ||
                                  merged.normalY[to] != normalY[from];
                        merged.normalX[to] = normalX[from];
                        merged.normalY[to] = normalY[from];
                    }
                }

                if (changed && !state.entries[target].normalsWritten) {
                    state.entries[target].normalsWritten = true;
                    ++state.outcome.normalComponents;
                }
            }
        }
    }
}

void TerrainWorldMergeBounds(TerrainWorldMergeState& state) noexcept {
    TerrainWorldEdit& edit = state.edit;
    Array<TerrainWorldBoundsValue> values(TerrainAllocator());
    Array<ObjectHandle> objects(TerrainAllocator());
    Array<uint8> chain(TerrainAllocator());
    ErrorCode shared = ErrorCode::None;
    if (auto resized = chain.TryResize(state.texels.MipChainByteSize()); !resized) {
        shared = resized.Error();
    }

    for (usize index = 0; index < state.entries.Size(); ++index) {
        TerrainWorldMergeEntry& entry = state.entries[index];
        if (!entry.heightsMerged || entry.heightsFailed) {
            continue;
        }

        const TerrainMergedData& merged = edit.EditData(index).merged;
        TerrainWorldBoundsValue value;
        value.index = index;
        ErrorCode failure = shared;
        if (failure == ErrorCode::None) {
            if (auto resized = value.deltas.TryResize(state.texels.MipToMipMaxDeltaCount());
                !resized) {
                failure = resized.Error();
            } else if (auto built = TerrainRenderData::BuildHeightmapMips(
                           state.texels, merged.heights.View(), merged.normalX.View(),
                           merged.normalY.View(), chain.View());
                       !built) {
                failure = built.Error();
            } else if (auto box = TerrainRenderData::ComputeHeightBounds(state.texels, chain.View(),
                                                                         value.deltas.View());
                       !box) {
                failure = box.Error();
            } else {
                value.box = box.Value();
            }
        }

        if (failure == ErrorCode::None) {
            if (auto pushed = objects.TryPushBack(edit.ComponentAt(index)); !pushed) {
                failure = pushed.Error();
            } else if (auto added = values.TryPushBack(Move(value)); !added) {
                (void)objects.TryPopBack();
                failure = added.Error();
            }
        }

        if (failure != ErrorCode::None) {
            TerrainWorldMergeLogFailure(state, index, "bounds", failure);
            state.Fail(failure);
            entry.heightsFailed = true;
        }
    }

    if (objects.IsEmpty()) {
        return;
    }

    TerrainWorldBoundsWrite write;
    write.world = &state.world;
    write.values = values.View();
    if (state.deferFieldWrites) {
        // 끄는 동안은 쓰지 않는다(EditObjects Busy). 값이 바뀌는 component는 놓을 때 쓴다(읽지
        // 못하면 바뀐 것으로 본다 — 놓을 때의 처리가 오류를 낸다).
        for (usize object = 0; object < values.Size(); ++object) {
            if (TerrainWorldBoundsDiffer(&write, objects[object], static_cast<uint32>(object))) {
                state.entries[values[object].index].heightsDeferred = true;
            }
        }

        return;
    }

    Array<PropertyPathBuffer> paths(TerrainAllocator());
    Array<EditItem> items(TerrainAllocator());
    ErrorCode failure = ErrorCode::None;
    if (auto resized = write.errors.TryResize(objects.Size()); !resized) {
        failure = resized.Error();
    } else if (auto parsed = TerrainWorldMergeFieldItems(
                   state.world, Span<const StringView>(TerrainWorldBoundsFields), paths, items);
               !parsed) {
        failure = parsed.Error();
    } else {
        const EditRequest request{
            .objects = objects.View(), .items = items.View(), .origin = EditOrigin::Tool};
        auto edited = EditObjects(state.world.Objects(), state.access, request,
                                  &TerrainWorldBoundsWriteOne, &write, &TerrainWorldBoundsDiffer);
        if (!edited) {
            failure = edited.Error();
        }
    }

    for (usize object = 0; object < values.Size(); ++object) {
        const ErrorCode error = failure != ErrorCode::None ? failure : write.errors[object];
        if (error == ErrorCode::None) {
            continue;
        }

        const usize index = values[object].index;
        TerrainWorldMergeLogFailure(state, index, "bounds", error);
        state.Fail(error);
        state.entries[index].heightsFailed = true;
    }
}

Result<TerrainMergeOutcome>
TerrainWorldMerge::Process(World& world, const Guid& terrainGuid,
                           TerrainPaintLayerSource& paintLayers, TerrainCollisionSource& collision,
                           const ObjectAccessContext& access,
                           const TerrainWorldMergeOptions& options) noexcept {
    using ProcessResult = Result<TerrainMergeOutcome>;
    TerrainWorldSubsystem* subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        return ProcessResult::Failure(ErrorCode::NotFound);
    }

    TerrainMergeBatch batch;
    if (auto taken = subsystem->TakeMergeRequests(terrainGuid, batch); !taken) {
        return ProcessResult::Failure(taken.Error());
    }

    if (batch.IsEmpty()) {
        return ProcessResult::Success(TerrainMergeOutcome{});
    }

    // 병합은 layer 평면을 쓰지 않는다(기록할 것이 없다).
    TerrainDiscardChangeSink sink;
    auto opened = TerrainWorldEdit::Open(world, terrainGuid, sink);
    const TerrainInfo* info = subsystem->FindInfo(terrainGuid);
    auto texels = info != nullptr ? TerrainComponentTexels::Create(info->SubsectionSizeQuads(),
                                                                   info->NumSubsections())
                                  : Result<TerrainComponentTexels>::Failure(ErrorCode::NotFound);
    auto group = options.holdGroups
                     ? Result<TerrainGroupNeighbors>::Success(TerrainGroupNeighbors::Held())
                     : TerrainGroupNeighbors::Find(world, terrainGuid);
    if (!opened || !texels || !group) {
        TerrainWorldRestoreBatch(*subsystem, terrainGuid, batch);
        return ProcessResult::Failure(!opened   ? opened.Error()
                                      : !texels ? texels.Error()
                                                : group.Error());
    }

    TerrainWorldEdit& edit = opened.Value();
    auto patches = edit.PatchesBelow(edit.LayerCount());
    auto appliedPatches = edit.AppliedPatches();
    auto brushStages = edit.BrushStages();
    if (!patches || !appliedPatches || !brushStages) {
        TerrainWorldRestoreBatch(*subsystem, terrainGuid, batch);
        return ProcessResult::Failure(!patches          ? patches.Error()
                                      : !appliedPatches ? appliedPatches.Error()
                                                        : brushStages.Error());
    }

    TerrainWorldMergeState state{
        .world = world,
        .subsystem = *subsystem,
        .info = *info,
        .edit = edit,
        .access = access,
        .texels = texels.Value(),
        .group = group.Value(),
        .patches = patches.Value(),
        .appliedPatches = appliedPatches.Value(),
        .brushStages = brushStages.Value(),
        .entries = Array<TerrainWorldMergeEntry>(TerrainAllocator()),
        .indices = HashMap<ObjectHandle, usize>(TerrainAllocator()),
        .firstError = ErrorCode::None,
        .outcome = TerrainMergeOutcome{},
        .deferFieldWrites = options.deferFieldWrites,
        .groupTerrains = options.groupTerrains,
        .missingPatchLevels = options.missingPatchLevels,
        .heightChanges = options.heightChanges,
    };
    TerrainWorldMergeEntry initial;
    initial.requested = batch.full;
    ErrorCode prepared = ErrorCode::None;
    if (auto reserved = state.entries.TryReserve(edit.ComponentCount()); !reserved) {
        prepared = reserved.Error();
    } else {
        for (usize index = 0; index < edit.ComponentCount() && prepared == ErrorCode::None;
             ++index) {
            (void)state.entries.TryPushBack(initial);
            if (auto inserted = state.indices.Insert(edit.ComponentAt(index), index); !inserted) {
                prepared = inserted.Error();
            }
        }
    }

    if (prepared != ErrorCode::None) {
        Log::Error(LogTerrainTools,
                   "Terrain {Terrain} merge requests could not be prepared and were put back: "
                   "{Error}",
                   terrainGuid, ErrorCodeName(prepared));
        TerrainWorldRestoreBatch(*subsystem, terrainGuid, batch);
        return ProcessResult::Failure(prepared);
    }

    // 묶음 열기가 사라진 항목을 정리했다(그 component의 예약은 처리할 곳이 없다).
    for (const TerrainMergeRequest& request : batch.components) {
        const usize index = state.IndexOf(request.component);
        if (index != state.entries.Size()) {
            state.entries[index].requested = state.entries[index].requested | request.kind;
        }
    }

    // 되살릴 때 예약하지 못해 편집 소스에 남은 병합도 함께 한다(5.4절 "남은 병합의 저장"). 못
    // 끝낸 종류는 아래에서 예약으로 되돌아간다.
    for (usize index = 0; index < state.entries.Size(); ++index) {
        TerrainMergeKind& pending = edit.EditData(index).merged.pending;
        if (pending == TerrainMergeKind::None) {
            continue;
        }

        state.entries[index].requested = state.entries[index].requested | pending;
        pending = TerrainMergeKind::None;
        TerrainWorldNotePendingTaken(world, *subsystem, terrainGuid, edit.ComponentAt(index));
    }

    if (auto loaded = TerrainWorldLoadPatchImages(state); !loaded) {
        Log::Error(LogTerrainTools,
                   "Terrain {Terrain} could not prepare the textures of its patches: {Error}",
                   terrainGuid, ErrorCodeName(loaded.Error()));
        state.Fail(loaded.Error());
    }

    TerrainWorldMergeHeights(state);
    TerrainWorldMergeNormals(state);
    TerrainWorldMergeGroupRows(state);
    TerrainWorldMergeBounds(state);
    TerrainWorldMergeWeights(state, paintLayers);
    TerrainWorldMergeAllocations(state, paintLayers);
    TerrainWorldMergeCollision(state, collision);
    TerrainWorldMergeStorePatches(state);

    for (usize index = 0; index < state.entries.Size(); ++index) {
        TerrainWorldMergeEntry& entry = state.entries[index];
        TerrainMergeKind changed = TerrainMergeKind::None;
        if (entry.heightsMerged || entry.normalsWritten) {
            changed = changed | TerrainMergeKind::Heightmap;
        }

        if (entry.weightsMerged || entry.allocationsWritten) {
            changed = changed | TerrainMergeKind::Weightmap;
        }

        if (changed != TerrainMergeKind::None) {
            const ObjectHandle component = edit.ComponentAt(index);
            if (auto notified = subsystem->NotifyMergedDataChanged(terrainGuid, component, changed);
                !notified) {
                TerrainWorldMergeLogFailure(state, index, "notify", notified.Error());
                state.Fail(notified.Error());
                entry.heightsFailed = entry.heightsFailed || entry.heightsMerged;
                entry.weightsFailed = entry.weightsFailed || entry.weightsMerged;
                // 법선·배치만 바뀐 component도 다음 처리가 다시 알리게 그 종류를 예약한다.
                if (entry.normalsWritten && !entry.heightsMerged) {
                    entry.requested = entry.requested | TerrainMergeKind::Heightmap;
                }

                if (entry.allocationsWritten && !entry.weightsMerged) {
                    entry.requested = entry.requested | TerrainMergeKind::Weightmap;
                }
            }
        }

        if (entry.heightsDeferred || entry.weightsDeferred) {
            ++state.outcome.deferredComponents;
        }

        state.outcome.blockedComponents += entry.isBlocked ? 1 : 0;

        TerrainMergeKind remaining = TerrainMergeKind::None;
        if (HasTerrainMergeKind(entry.requested, TerrainMergeKind::Heightmap) &&
            (!entry.heightsMerged || entry.heightsFailed || entry.heightsDeferred)) {
            remaining = remaining | TerrainMergeKind::Heightmap;
        }

        if (HasTerrainMergeKind(entry.requested, TerrainMergeKind::Weightmap) &&
            (!entry.weightsMerged || entry.weightsFailed)) {
            remaining = remaining | TerrainMergeKind::Weightmap;
        }

        if (entry.collisionAgain) {
            remaining = remaining | TerrainMergeKind::Collision;
        }

        if (remaining != TerrainMergeKind::None &&
            !TerrainWorldRequestAgain(*subsystem, terrainGuid, edit.ComponentAt(index),
                                      remaining)) {
            // 예약하지 못한 종류는 편집 소스에 남긴다. 다음 저장에 적히고 다음 처리가 다시 한다.
            TerrainMergeKind& pending = edit.EditData(index).merged.pending;
            pending = pending | remaining;
        }
    }

    TerrainWorldMergeGroupRequests(state);
    if (state.firstError != ErrorCode::None) {
        return ProcessResult::Failure(state.firstError);
    }

    return ProcessResult::Success(state.outcome);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
