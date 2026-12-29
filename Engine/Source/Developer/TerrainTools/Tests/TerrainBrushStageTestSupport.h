#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Terrain/Edit/TerrainBrushStageData.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <TerrainTools/Edit/TerrainCombinedEnd.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/ScriptBrush/TerrainBrushStageResult.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <TerrainTools/World/TerrainWorldMerge.h>
#include <TestSupport/Test.h>

#include "TerrainScriptBrushTestSupport.h"

// 스크립트 brush의 결과를 손으로 적는 시험 지형이다(Docs/Design/Terrain 18.5절). 그리는 일은 하지
// 않는다.
namespace rocks::test::terrain_edit_layer_ops {

inline constexpr OpsTargetLayer BrushStageTargets[] = {
    {"Grass", OpsGrass}, {"Rock", OpsRock}, {"Sand", OpsSand}};
// Upper가 아래 값에 더하는 높이다.
inline constexpr int32 BrushStageUpperOffset =
    static_cast<int32>(OpsUpperHeight) - static_cast<int32>(TerrainHeightCodec::DefaultHeight);

inline ContentHash BrushStageState(uint8 value) noexcept {
    ContentHash state;
    state.bytes[0] = value;
    return state;
}

// 모든 정점의 weight가 고른 칠 layer 하나의 결과다.
inline TerrainBrushStagePaintResult BrushStagePaint(const AssetId& layerInfo, uint8 input,
                                                    uint8 output) noexcept {
    TerrainBrushStagePaintResult result;
    result.layerInfo = layerInfo;
    CHECK(result.input.TryResize(OpsVertices) && result.output.TryResize(OpsVertices));
    for (uint8& value : result.input) {
        value = input;
    }

    for (uint8& value : result.output) {
        value = output;
    }

    return result;
}

// 칠한 지형이다. 칠 layer는 BrushStageTargets이고, 결과는 주인의 component에 적는다.
struct BrushStageScene : ScriptBrushScene {
    explicit BrushStageScene(bool withRegion = false) noexcept
        : ScriptBrushScene(BrushStageTargets, true, withRegion) {
    }

    // layer에 붙인 brush를 놓는다.
    ObjectHandle Attach(usize layer, bool affectsHeight, int32 order = 0) noexcept {
        const ObjectHandle brush = Add();
        Assign(brush, scene.owner, OpsLayerGuid(layer), order);
        Change(brush, [&](TestTerrainBrush& value) noexcept {
            CHECK(value.SetAffectsHeight(affectsHeight));
        });
        return brush;
    }

    // brush가 이름이 names인 칠 layer를 바꾸게 한다.
    template <usize Count>
    void Paint(ObjectHandle brush, const char* const (&names)[Count]) noexcept {
        Array<String> layers(TerrainAllocator());
        for (const char* const name : names) {
            String text(TerrainAllocator());
            CHECK(text.TryAssign(StringView(name)));
            CHECK(layers.TryPushBack(Move(text)));
        }

        Change(brush, [&](TestTerrainBrush& value) noexcept {
            CHECK(value.SetAffectsWeights(true));
            CHECK(value.SetAffectedLayers(layers));
        });
    }

    // 지형 전체의 높이와 weight를 병합한다.
    void Process() noexcept {
        OpsPaintTable paintLayers;
        REQUIRE(scene.Subsystem().RequestFullMerge(
            OpsTerrainGuid(), TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap));
        REQUIRE(TerrainWorldMerge::Process(GetWorld(), OpsTerrainGuid(), paintLayers,
                                           TerrainTestCollision(), GetWorld().Access()));
    }

    // component의 결과 행을 읽거나 고친다. 앞뒤로 편집 소스가 유효한지 본다.
    template <class Fn>
    void Rows(ObjectHandle component, Fn&& use) noexcept {
        CHECK(GetWorld().With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
            REQUIRE(value.EditData() != nullptr);
            CHECK(value.EditData()->Validate());
            use(value.EditData()->merged.brushStages);
            CHECK(value.EditData()->Validate());
        }));
    }

    // 주인 component의 행이 하나이고 그 낡은 종류가 kinds인지다.
    bool HasOneRow(usize layer, TerrainMergeKind kinds) noexcept {
        bool isSame = false;
        Rows(scene.component, [&](Array<TerrainBrushStageData>& rows) noexcept {
            isSame = rows.Size() == 1 && rows[0].layer == OpsLayerGuid(layer) &&
                     rows[0].StaleKinds() == kinds;
        });
        return isSame;
    }

    usize RowCount() noexcept {
        usize count = 0;
        Rows(scene.component,
             [&](Array<TerrainBrushStageData>& rows) noexcept { count = rows.Size(); });
        return count;
    }

    // 주인 component의 layer 데이터를 바꾼다. 병합은 예약하지 않는다.
    template <class Fn>
    void ChangeData(usize layer, Fn&& change) noexcept {
        CHECK(GetWorld().With<TerrainComponent>(
            scene.component, [&](TerrainComponent& value) noexcept {
                REQUIRE(value.EditData() != nullptr);
                auto position = value.EditData()->FindLayerIndex(OpsLayerGuid(layer));
                REQUIRE(position);
                change(value.EditData()->layers[position.Value()]);
            }));
    }

    void SetHeight(usize layer, usize vertex, uint16 height) noexcept {
        ChangeData(layer,
                   [&](TerrainEditLayerData& data) noexcept { data.heights[vertex] = height; });
    }

    // 주인 component의 병합 결과다.
    Array<uint16> Merged() noexcept {
        Array<uint16> heights(TerrainAllocator());
        CHECK(GetWorld().With<TerrainComponent>(
            scene.component, [&](TerrainComponent& value) noexcept {
                REQUIRE(value.EditData() != nullptr);
                CHECK(heights.TryAppend(value.EditData()->merged.heights.View()));
            }));
        return heights;
    }

    // 맨 아래 layer부터 layer까지 병합한 높이다.
    Array<uint16> Combined(usize layer,
                           TerrainCombinedEnd end = TerrainCombinedEnd::LayerData) noexcept {
        Array<uint16> heights(TerrainAllocator());
        TerrainDiscardChangeSink sink;
        auto edit = TerrainWorldEdit::Open(GetWorld(), OpsTerrainGuid(), sink);
        CHECK(edit && heights.TryResize(OpsVertices));
        if (edit) {
            CHECK(edit.Value().ReadCombinedHeights(OpsLayerGuid(layer), Whole(), heights.View(),
                                                   end));
        }

        return heights;
    }

    // brush를 그린 것처럼 layer의 높이 결과를 적는다. shape(정점, 입력)이 출력이다. 병합이
    // 필요한지를 돌려준다.
    template <class Shape>
    bool StoreHeights(usize layer, uint8 state, Shape&& shape) noexcept {
        Array<uint16> input = Combined(layer);
        Array<uint16> output(TerrainAllocator());
        CHECK(output.TryResize(input.Size()));
        for (usize index = 0; index < output.Size(); ++index) {
            output[index] = shape(index, input[index]);
        }

        bool isChanged = false;
        Rows(scene.component, [&](Array<TerrainBrushStageData>& rows) noexcept {
            auto stored = StoreTerrainBrushHeights(
                rows, OpsLayerGuid(layer), BrushStageState(state), Move(input), Move(output));
            CHECK(stored);
            isChanged = stored && stored.Value();
        });
        return isChanged;
    }

    template <usize Count>
    bool StoreWeights(usize layer, uint8 state,
                      TerrainBrushStagePaintResult (&&results)[Count]) noexcept {
        Array<TerrainBrushStagePaintResult> list(TerrainAllocator());
        for (TerrainBrushStagePaintResult& result : results) {
            CHECK(list.TryPushBack(Move(result)));
        }

        bool isChanged = false;
        Rows(scene.component, [&](Array<TerrainBrushStageData>& rows) noexcept {
            auto stored = StoreTerrainBrushWeights(rows, OpsLayerGuid(layer),
                                                   BrushStageState(state), Move(list));
            CHECK(stored);
            isChanged = stored && stored.Value();
        });
        return isChanged;
    }

    static constexpr TerrainVertexRect Whole() noexcept {
        return {IntVec2{0, 0}, IntVec2{OpsQuads, OpsQuads}};
    }
};

} // namespace rocks::test::terrain_edit_layer_ops

#endif // ROCKS_WITH_EDITOR_DATA
