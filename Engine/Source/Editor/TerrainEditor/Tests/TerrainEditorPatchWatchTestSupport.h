#pragma once

// 지형 패치 감시 시험의 공용 틀이다(Docs/Design/Terrain 15.7절 — 에디터 데이터 빌드): 병합 처리기를
// 단 두 칸짜리 지형과 그 병합 결과. TerrainEditorPatchWatchTests, TerrainEditorPatchEditTests가
// 쓴다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <TerrainEditor/TerrainEditorMerge.h>

#include "../../../Developer/TerrainTools/Tests/TerrainGroupTestSupport.h"
#include "../../../Developer/TerrainTools/Tests/TerrainPatchTestSupport.h"
#include "TerrainEditorTestSupport.h"

namespace rocks::test::terrain_editor_patch {

using terrain_editor::EditorScene;
using namespace terrain_edit_layer_ops;

// 두 칸의 병합 결과다.
struct PatchShape {
    Array<uint16> heights{TerrainAllocator()};
    Array<uint8> holes{TerrainAllocator()};

    bool operator==(const PatchShape& other) const noexcept {
        return Same(heights, other.heights) && Same(holes, other.holes);
    }

private:
    template <class T>
    static bool Same(const Array<T>& left, const Array<T>& right) noexcept {
        bool same = left.Size() == right.Size();
        for (usize index = 0; same && index < left.Size(); ++index) {
            same = left[index] == right[index];
        }

        return same;
    }
};

// 처리기를 단 두 칸짜리 지형이다. 패치는 아직 없고 병합이 끝나 있다.
struct PatchWatchScene {
    explicit PatchWatchScene(rocks::config::ConfigContext* settings = nullptr) noexcept
        : editor(OpsLayerCount, false, true, settings),
          merge(editor.GetWorld(), editor.History(), paint, TerrainTestCollision(),
                TerrainTestSplineModulation(), TerrainTestSplineMeshes()),
          patches(editor.scene) {
        if (!editor.ready) {
            return;
        }

        auto unrecorded = editor.History().BeginUnrecorded();
        ready = unrecorded && patches.Prepare();
        if (ready) {
            patches.Merge(base.heights, base.holes);
            ready = merge.Attach().IsOk();
        }
    }

    ~PatchWatchScene() {
        merge.Detach();
    }

    // 패치를 기록 없이 놓는다(레벨을 연 것과 같다).
    ObjectHandle Add(const PatchPlan& plan) noexcept {
        auto unrecorded = editor.History().BeginUnrecorded();
        CHECK(unrecorded);
        return patches.Add(plan);
    }

    // 지금 저장된 모양이다. 남은 예약이 없고, 처음부터 다시 병합한 것과 같아야 한다.
    PatchShape Shape() noexcept {
        PatchShape stored;
        PatchShape again;
        CHECK(!editor.scene.HasMerge());
        patches.Read(stored.heights, stored.holes);
        auto unrecorded = editor.History().BeginUnrecorded();
        CHECK(unrecorded);
        patches.Merge(again.heights, again.holes);
        CHECK(stored == again);
        return stored;
    }

    bool SetNumber(ObjectHandle patch, const char* name, double number, bool isFloat) noexcept {
        SystemAllocator allocator;
        FieldValue value(allocator);
        value.kind = isFloat ? ValueKind::Float32 : ValueKind::Float64;
        if (isFloat) {
            value.float32 = static_cast<float>(number);
        } else {
            value.float64 = number;
        }

        return terrain_group::GroupEditField(
            editor.GetWorld(), ObjectTypeIdOf<TerrainCircleHeightPatch>(), patch, name, value);
    }

    EditorScene editor;
    OpsPaintTable paint;
    TerrainEditorMerge merge;
    PatchPlacer patches;
    PatchShape base;
    bool ready = false;
};

} // namespace rocks::test::terrain_editor_patch

#endif // ROCKS_WITH_EDITOR_DATA
