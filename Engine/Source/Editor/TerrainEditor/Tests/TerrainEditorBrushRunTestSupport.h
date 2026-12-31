#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Error.h>
#include <Core/Move.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Edit/TerrainBrushStageData.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <TerrainEditor/TerrainEditorBrushes.h>
#include <TerrainEditor/TerrainEditorMerge.h>
#include <TestSupport/Test.h>

#include "../../../Runtime/Terrain/Tests/TerrainBrushTestSupport.h"
#include "TerrainEditorTestSupport.h"
#include "TerrainMemoryBrushRenderer.h"

// 메모리에 그리는 스크립트 brush를 처리기와 함께 돌리는 시험 지형이다(Docs/Design/Terrain 18.6절).
namespace rocks::test::terrain_editor {

// Upper가 아래 값에 더하는 높이다.
inline constexpr int32 BrushRunUpperOffset =
    static_cast<int32>(OpsUpperHeight) - static_cast<int32>(TerrainHeightCodec::DefaultHeight);
// brush가 없을 때의 병합 높이다.
inline constexpr int32 BrushRunFlat = static_cast<int32>(OpsBaseHeight) + BrushRunUpperOffset;
// Settle이 기다리는 프레임의 상한이다. 넘으면 끝나지 않는 것이다.
inline constexpr uint32 BrushRunMaxFrames = 64;

struct BrushRunScene {
    BrushRunScene() noexcept
        : editor(OpsLayerCount), types(editor.scene.fixture.types, editor.scene.fixture.world),
          merge(editor.GetWorld(), editor.History(), paint, TerrainTestCollision(),
                TerrainTestSplineModulation(), TerrainTestSplineMeshes()) {
        ready = editor.ready && merge.Attach().IsOk();
        Brushes().SetRenderer(&renderer);
    }

    ~BrushRunScene() {
        merge.Detach();
        Brushes().SetRenderer(nullptr);
        CHECK(renderer.LiveCount() == 0);
        // 편집 객체가 World를 빌린다. 형을 풀기 전에 World가 사라지므로 먼저 없앤다.
        editor.editing.Reset();
    }

    World& GetWorld() noexcept {
        return editor.GetWorld();
    }

    TerrainEditorBrushes& Brushes() noexcept {
        return merge.Brushes();
    }

    template <class Fn>
    void Change(ObjectHandle brush, Fn&& change) noexcept {
        CHECK(GetWorld().With<TestTerrainBrush>(brush, change));
    }

    // layer에 붙어 높이 값을 units만큼 올리는 brush를 놓는다.
    ObjectHandle AddRaise(usize layer, int32 units, int32 order = 0) noexcept {
        auto spawned = GetWorld().SpawnActor<TestTerrainBrush>();
        CHECK(spawned);
        if (!spawned) {
            return {};
        }

        auto ref = GetWorld().MakeEntityRef(TerrainAllocator(), editor.scene.owner);
        CHECK(ref);
        if (ref) {
            Change(spawned.Value(), [&](TestTerrainBrush& value) noexcept {
                CHECK(value.SetTerrain(ref.Value()));
                CHECK(value.SetEditLayer(OpsLayerGuid(layer)));
                CHECK(value.SetOrder(order));
                CHECK(value.SetAffectsHeight(true));
            });
        }

        Raise(spawned.Value(), units);
        return spawned.Value();
    }

    // brush가 올리는 값을 바꾼다. 저장되는 필드가 아니므로 이것만으로는 다시 돌지 않는다.
    void Raise(ObjectHandle brush, int32 units) noexcept {
        OnRender(brush,
                 [this, units](TestTerrainBrush& value,
                               const TerrainBrushLayer& layer) noexcept -> Result<void> {
                     CHECK(layer.target == TerrainBrushTarget::Height && layer.layerName.IsEmpty());
                     CHECK(layer.area.sizeX == OpsSide && layer.area.sizeY == OpsSide);
                     const double scale = layer.area.toWorld.scale.z;
                     const float added = static_cast<float>(units * scale / 128.0);
                     renderer.DrawHeights(value.OutputTarget(), [added](float height) noexcept {
                         return height + added;
                     });
                     return Result<void>::Success();
                 });
    }

    template <class Fn>
    void OnRender(ObjectHandle brush, Fn&& render) noexcept {
        auto made = Function<Result<void>(TestTerrainBrush&, const TerrainBrushLayer&)>::TryCreate(
            TerrainAllocator(), Forward<Fn>(render));
        CHECK(made);
        Change(brush,
               [&](TestTerrainBrush& value) noexcept { value.onRender = Move(made.Value()); });
    }

    // 프레임 하나다. 앞 프레임이 시작한 묶음은 그 앞에 끝난다.
    void Frame() noexcept {
        renderer.Complete();
        merge.Tick();
    }

    // 할 일이 없어질 때까지 프레임을 돌린다.
    void Settle() noexcept {
        for (uint32 frame = 0; frame < BrushRunMaxFrames; ++frame) {
            Frame();
            if (!Brushes().IsBusy() && !merge.HasNewRequests()) {
                return;
            }
        }

        // 끝나지 않는다.
        CHECK(false);
    }

    uint32 Rendered(ObjectHandle brush) noexcept {
        uint32 rendered = 0;
        Change(brush, [&](TestTerrainBrush& value) noexcept { rendered = value.rendered; });
        return rendered;
    }

    // 병합한 높이가 모두 expected인지다.
    bool IsFlat(int32 expected) noexcept {
        bool isSame = false;
        CHECK(GetWorld().With<TerrainComponent>(
            editor.scene.component, [&](TerrainComponent& value) noexcept {
                REQUIRE(value.EditData() != nullptr);
                isSame = value.EditData()->merged.heights.Size() == OpsVertices;
                for (const uint16 height : value.EditData()->merged.heights) {
                    isSame = isSame && static_cast<int32>(height) == expected;
                }
            }));
        return isSame;
    }

    // component의 결과 행이다. 모두의 낡은 종류를 합쳐 돌려준다.
    TerrainMergeKind StaleKinds(usize& rows) noexcept {
        TerrainMergeKind stale = TerrainMergeKind::None;
        CHECK(GetWorld().With<TerrainComponent>(
            editor.scene.component, [&](TerrainComponent& value) noexcept {
                REQUIRE(value.EditData() != nullptr);
                CHECK(value.EditData()->Validate());
                rows = value.EditData()->merged.brushStages.Size();
                for (const TerrainBrushStageData& row : value.EditData()->merged.brushStages) {
                    stale = stale | row.StaleKinds();
                }
            }));
        return stale;
    }

    // 단 count개의 결과가 모두 맞는지다.
    bool IsCurrent(usize count) noexcept {
        usize rows = 0;
        const TerrainMergeKind stale = StaleKinds(rows);
        return rows == count && stale == TerrainMergeKind::None;
    }

    // Base의 높이를 모두 height로 바꾸고 병합을 예약한다.
    void SetBase(uint16 height) noexcept {
        CHECK(GetWorld().With<TerrainComponent>(
            editor.scene.component, [&](TerrainComponent& value) noexcept {
                REQUIRE(value.EditData() != nullptr);
                auto index = value.EditData()->FindLayerIndex(OpsLayerGuid(OpsBase));
                REQUIRE(index);
                for (uint16& vertex : value.EditData()->layers[index.Value()].heights) {
                    vertex = height;
                }
            }));
        CHECK(editor.scene.Subsystem().RequestMerge(OpsTerrainGuid(), editor.scene.component,
                                                    TerrainMergeKind::Heightmap));
        merge.NoticeRequests();
    }

    EditorScene editor;
    TerrainBrushTypes types;
    OpsPaintTable paint;
    MemoryBrushRenderer renderer;
    TerrainEditorMerge merge;
    bool ready = false;
};

} // namespace rocks::test::terrain_editor

#endif // ROCKS_WITH_EDITOR_DATA
