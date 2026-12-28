#pragma once

// World의 지형을 붓으로 고치는 시험의 공용 틀이다(Docs/Design/Terrain 8.9.2절 — 에디터 데이터
// 빌드): 작은 지형 장면, 더한 edit layer, 칠한 바위, 되돌릴 수 있는 기록 sink.
// TerrainLayerHeightsTests, TerrainSculptStrokeTests, TerrainRampTests, TerrainHoleStrokeTests,
// TerrainRegionBrushTests, TerrainMirrorTests, TerrainRegionBoxTests, TerrainRegionPasteTests가
// 쓴다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Terrain/Edit/TerrainEditLayerWeights.h>
#include <Terrain/EditLayers/TerrainToolTargetType.h>
#include <TerrainTools/Edit/TerrainChangeRecord.h>
#include <TerrainTools/Edit/TerrainRecordDirection.h>
#include <TerrainTools/Edit/TerrainWeightPlaneRecord.h>
#include <TerrainTools/World/TerrainComponentOps.h>
#include <TerrainTools/World/TerrainCreateTargetLayer.h>

#include "TerrainComponentOpsTestSupport.h"

namespace rocks::test::terrain_sculpt_world {

using namespace terrain_component_ops;

// 기록을 사본으로 쥐고 거꾸로 적용할 수 있는 sink다.
class UndoSink final : public TerrainChangeSink {
public:
    struct Held {
        TerrainChangeRecord where;
        Array<uint16> heights{TerrainAllocator()};
        Array<uint8> weights{TerrainAllocator()};
        bool exists = true;
        // 참이면 plane의 기록이다. 뺀 평면은 removed가 쥔다.
        bool isPlane = false;
        TerrainWeightPlaneRecord plane;
        TerrainEditLayerWeights removed;
    };

    Result<void> RecordChange(const TerrainChangeRecord& change) noexcept override {
        Held held;
        held.where = change;
        held.where.before16 = {};
        held.where.before8 = {};
        held.exists = change.planeExisted;
        if (auto appended = held.heights.TryAppend(change.before16); !appended) {
            return appended;
        }

        if (auto appended = held.weights.TryAppend(change.before8); !appended) {
            return appended;
        }

        return records.TryPushBack(Move(held));
    }

    Result<void> RecordLayerEntry(const TerrainLayerEntryRecord& entry) noexcept override {
        (void)entry;
        return Result<void>::Success();
    }

    Result<void> RecordWeightPlane(const TerrainWeightPlaneRecord& plane) noexcept override {
        Held held;
        held.isPlane = true;
        held.plane = plane;
        held.where.component = plane.component;
        if (plane.removed != nullptr) {
            held.removed.layerInfo = plane.removed->layerInfo;
            if (!held.removed.weights.TryAppend(plane.removed->weights) ||
                !held.removed.alpha.TryAppend(plane.removed->alpha)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        return records.TryPushBack(Move(held));
    }

    // 마지막 기록부터 앞 값을 되돌린다.
    void Undo(World& world) noexcept {
        for (usize index = records.Size(); index > 0; --index) {
            Held& held = records[index - 1];
            auto undone = world.With<TerrainComponent>(
                held.where.component, [&](TerrainComponent& component) noexcept {
                    if (held.isPlane) {
                        held.plane.removed =
                            held.plane.replacement.IsNull() ? &held.removed : nullptr;
                        return component.EditData() != nullptr &&
                               TerrainApplyWeightPlane(*component.EditData(), held.plane,
                                                       TerrainRecordDirection::Undo)
                                   .IsOk();
                    }

                    return component.EditData() != nullptr &&
                           TerrainSwapChangeRect(*component.EditData(), held.where,
                                                 held.heights.View(), held.weights.View(),
                                                 held.exists)
                               .IsOk();
                });
            CHECK(undone);
            CHECK(undone && undone.Value());
        }

        records.Clear();
    }

    Array<Held> records{TerrainAllocator()};
};

// 7 quad component로 만든 지형 하나다. 첫 칸은 (0, 0)이고 edit layer는 하나다.
struct SculptScene {
    // hasPattern이면 PartsHeight 무늬, 아니면 높이 0이다. hasLayers면 풀과 바위가 지형의 칠 layer
    // 목록에 있다.
    SculptScene(int32 countX, int32 countY, bool hasPattern, bool hasLayers = false) noexcept {
        if (!fixture.Ready()) {
            return;
        }

        TerrainCreateParams params = PartsParams(countX, countY);
        params.location = Vec3d(0.0, 0.0, OriginZ);
        const TerrainCreateTargetLayer layers[] = {{fixture.Intern("Grass"), OpsGrass},
                                                   {fixture.Intern("Rock"), OpsRock}};
        if (hasLayers) {
            params.targetLayers = Span<const TerrainCreateTargetLayer>(layers);
        }

        Array<uint16> heights(TerrainAllocator());
        if (hasPattern && !PartsHeights(params.sizing, heights)) {
            return;
        }

        guid = PartsCreate(GetWorld(), params, heights.View());
        Array<PartsValues> values(TerrainAllocator());
        if (guid == Guid{} || !PartsRead(GetWorld(), guid, values)) {
            return;
        }

        base = values[0].layers[0].layerGuid;
        owner = PartsInfo(GetWorld(), guid)->Owner();
        ready = base != Guid{};
    }

    World& GetWorld() noexcept {
        return *fixture.world;
    }

    TerrainWorldSubsystem& Subsystem() noexcept {
        return *fixture.Subsystem();
    }

    // 맨 위에 표준 layer를 더하고 높이 alpha를 정한다. 실패하면 빈 Guid다.
    Guid AddLayer(float alpha) noexcept {
        TerrainSettings settings(TerrainAllocator());
        TerrainDiscardChangeSink discard;
        auto made = CreateTerrainEditLayer(
            GetWorld(), owner, ObjectTypeIdOf<TerrainStandardLayer>(), Name{}, settings, discard);
        if (!made || !SetTerrainEditLayerAlpha(GetWorld(), owner, made.Value(),
                                               TerrainToolTargetType::Heightmap, alpha)) {
            return Guid{};
        }

        return PartsMerge(GetWorld(), guid) ? made.Value() : Guid{};
    }

    // layer의 정점 (0, 0)–(lastVertex, lastVertex)를 바위로 칠하고 병합한다.
    bool PaintRock(const Guid& layer, int32 lastVertex) noexcept {
        Array<uint8> weights(TerrainAllocator());
        const usize width = static_cast<usize>(lastVertex) + 1;
        if (!weights.TryResize(width * width)) {
            return false;
        }

        for (uint8& weight : weights) {
            weight = 255;
        }

        {
            const TerrainVertexRect rect{IntVec2(0, 0), IntVec2(lastVertex, lastVertex)};
            TerrainDiscardChangeSink discard;
            auto edit = TerrainWorldEdit::Open(GetWorld(), guid, discard);
            if (!edit || !edit.Value().Data().WriteWeights(layer, OpsRock, rect, weights.View())) {
                return false;
            }
        }

        return Subsystem().RequestFullMerge(guid, TerrainMergeKind::Weightmap).IsOk() &&
               MergeWeights();
    }

    // 예약된 병합을 칠 layer까지 처리한다.
    bool MergeWeights() noexcept {
        OpsPaintTable paint;
        return TerrainWorldMerge::Process(GetWorld(), guid, paint, TerrainTestCollision(),
                                          GetWorld().Access())
            .IsOk();
    }

    bool RemoveComponent(IntVec2 key) noexcept {
        const ObjectHandle removed[] = {PartsComponent(GetWorld(), guid, key)};
        TerrainDiscardChangeSink discard;
        return RemoveTerrainComponents(GetWorld(), guid, removed, discard).IsOk() &&
               PartsMerge(GetWorld(), guid);
    }

    // layer의 정점 하나다. 정점을 가진 component가 없으면 0이다.
    uint16 LayerHeight(const Guid& layer, int32 x, int32 y) noexcept {
        return ReadOne<uint16>(x, y, [&](const TerrainEditData& data, Span<uint16> out) noexcept {
            return data.ReadHeights(layer, {IntVec2(x, y), IntVec2(x, y)}, out);
        });
    }

    // layer의 정점 하나에 칠한 weight다. 정점을 가진 component가 없으면 0이다.
    uint8 LayerWeight(const Guid& layer, const AssetId& layerInfo, int32 x, int32 y) noexcept {
        return ReadOne<uint8>(x, y, [&](const TerrainEditData& data, Span<uint8> out) noexcept {
            return data.ReadWeights(layer, layerInfo, {IntVec2(x, y), IntVec2(x, y)}, out);
        });
    }

    uint8 MergedWeight(const AssetId& layerInfo, int32 x, int32 y) noexcept {
        return ReadOne<uint8>(x, y, [&](const TerrainEditData& data, Span<uint8> out) noexcept {
            return data.ReadMergedWeights(layerInfo, {IntVec2(x, y), IntVec2(x, y)}, out);
        });
    }

    uint16 MergedHeight(int32 x, int32 y) noexcept {
        return ReadOne<uint16>(x, y, [&](const TerrainEditData& data, Span<uint16> out) noexcept {
            return data.ReadMergedHeights({IntVec2(x, y), IntVec2(x, y)}, out);
        });
    }

    static constexpr double OriginZ = 50.0;

    TerrainTestLogs logs;
    TerrainTestWorld fixture{WorldKind::Editor, true, true};
    Guid guid;
    Guid base;
    ObjectHandle owner{};
    bool ready = false;

private:
    template <class Value, class Read>
    Value ReadOne(int32 x, int32 y, Read&& read) noexcept {
        TerrainDiscardChangeSink discard;
        auto edit =
            TerrainWorldEdit::Open(GetWorld(), guid, {IntVec2(x, y), IntVec2(x, y)}, discard);
        CHECK(edit);
        if (!edit) {
            return 0;
        }

        Value value = 0;
        auto done = read(edit.Value().Data(), Span<Value>(&value, 1));
        CHECK(done);
        return done && done.Value().skippedVertices == 0 ? value : Value{0};
    }
};

} // namespace rocks::test::terrain_sculpt_world

#endif // ROCKS_WITH_EDITOR_DATA
