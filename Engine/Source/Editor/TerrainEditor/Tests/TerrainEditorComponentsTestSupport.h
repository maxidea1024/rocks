#pragma once

// 지형 component와 region 조작의 기록 시험이 함께 쓰는
// 장면이다(Docs/Design/Terrain 7.9.8절, 9.8.7절 — 에디터 데이터 빌드).
// TerrainEditorComponentsTests와 TerrainEditorRegionsTests가 쓴다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <TerrainEditor/TerrainEditorMerge.h>
#include <TerrainTools/World/TerrainComponentOps.h>
#include <TerrainTools/World/TerrainRegionOps.h>
#include <TestSupport/Test.h>

#include "../../../Developer/TerrainTools/Tests/TerrainComponentOpsTestSupport.h"
#include "TerrainEditorTestSupport.h"

namespace rocks::test::terrain_editor_components {

using namespace terrain_component_ops;
using namespace terrain_editor;

inline constexpr int32 ComponentsCountX = 3;
inline constexpr int32 ComponentsCountY = 2;
inline constexpr usize ComponentsCount = 6;
// undo와 redo를 되풀이하는 횟수다.
inline constexpr uint32 ComponentsRounds = 2;

// 처리기와 에디터 sink를 두고, 병합까지 끝난 3 × 2 지형으로 시작하는 장면이다. gridSize가 0이
// 아니면 component는 그 격자의 region이 갖는다.
struct ComponentsScene {
    explicit ComponentsScene(int32 gridSize = 0) noexcept
        : merge(editor.GetWorld(), editor.History(), paint, TerrainTestCollision(),
                TerrainTestSplineModulation(), TerrainTestSplineMeshes()) {
        if (!editor.ready) {
            return;
        }

        {
            auto unrecorded = editor.History().BeginUnrecorded();
            TerrainCreateParams params = PartsParams(ComponentsCountX, ComponentsCountY);
            params.gridSizeInComponents = gridSize;
            Array<uint16> heights(TerrainAllocator());
            guid = unrecorded && PartsHeights(params.sizing, heights)
                       ? PartsCreate(editor.GetWorld(), params, heights.View())
                       : Guid{};
        }

        ready = guid != Guid{} && merge.Attach().IsOk() && Read(before);
    }

    bool Read(Array<PartsValues>& out) noexcept {
        return PartsRead(editor.GetWorld(), guid, out);
    }

    // 지금 상태가 values와 같고(handle, 편집 소스, 병합 결과) 남은 예약이 없는지다.
    bool Is(const Array<PartsValues>& values) noexcept {
        Array<PartsValues> now(TerrainAllocator());
        return Read(now) && PartsSame(values, now, true) &&
               !editor.scene.Subsystem().HasMergeRequests(guid);
    }

    // 열린 Transaction 안에서 조작 하나로 더한다.
    Result<void> Add(Span<const IntVec2> keys) noexcept {
        if (auto begun = sink.BeginOperation(); !begun) {
            return begun;
        }

        Array<ObjectHandle> added(TerrainAllocator());
        auto result = AddTerrainComponents(editor.GetWorld(), guid, keys, sink, added);
        sink.EndOperation();
        return result;
    }

    // 열린 Transaction 안에서 조작 하나로 key 칸을 지운다.
    Result<void> Remove(IntVec2 key) noexcept {
        if (auto begun = sink.BeginOperation(); !begun) {
            return begun;
        }

        const ObjectHandle doomed[] = {PartsComponent(editor.GetWorld(), guid, key)};
        auto result = RemoveTerrainComponents(editor.GetWorld(), guid, doomed, sink);
        sink.EndOperation();
        return result;
    }

    // 열린 Transaction 안에서 region 격자를 바꾼다.
    Result<bool> SetGrid(int32 size) noexcept {
        if (auto begun = sink.BeginOperation(); !begun) {
            return Result<bool>::Failure(begun.Error());
        }

        auto result = ChangeTerrainGridSize(editor.GetWorld(), guid, size, sink);
        sink.EndOperation();
        return result;
    }

    const TerrainInfo& Info() noexcept {
        return *PartsInfo(editor.GetWorld(), guid);
    }

    void CheckQuiet() noexcept {
        CHECK(editor.BackendWarnings() == 0);
        CHECK(editor.EditorWarnings() == 0);
        CHECK(editor.EditorErrors() == 0);
        CHECK(editor.scene.logs.ToolWarnings() == 0);
        CHECK(editor.scene.logs.ToolErrors() == 0);
        CHECK(editor.scene.logs.Warnings() == 0);
        CHECK(editor.scene.logs.Errors() == 0);
    }

    EditorScene editor;
    OpsNoPaintLayers paint;
    TerrainEditorMerge merge;
    TerrainEditorChangeSink sink{editor.History(), editor.GetWorld()};
    Guid guid;
    Array<PartsValues> before{TerrainAllocator()};
    bool ready = false;
};

// 방금 끝난 조작을 되돌리고 다시 하기를 되풀이한다. 되돌리면 처음과, 다시 하면 조작 뒤와 같다.
inline void ComponentsUndoRounds(ComponentsScene& setup) noexcept {
    Array<PartsValues> after(TerrainAllocator());
    REQUIRE(setup.Read(after));
    CHECK(!PartsSame(setup.before, after, true));
    for (uint32 round = 0; round < ComponentsRounds; ++round) {
        REQUIRE(setup.editor.History().Undo());
        CHECK(setup.Is(setup.before));
        CHECK(setup.Info().CollisionComponentCount() == setup.before.Size());
        REQUIRE(setup.editor.History().Redo());
        CHECK(setup.Is(after));
        CHECK(setup.Info().CollisionComponentCount() == after.Size());
    }
}

} // namespace rocks::test::terrain_editor_components

#endif // ROCKS_WITH_EDITOR_DATA
