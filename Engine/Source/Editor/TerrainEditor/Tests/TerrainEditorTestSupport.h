#pragma once

// 지형 에디터 시험 공용 틀이다(Docs/Design/Terrain 5.7절 TN2d4a2 — 에디터 데이터 빌드): edit layer
// 조작 장면(OpsScene)에 편집 기반(RegistryEditing — Transaction 기록부)을 얹고, 지형 에디터·
// 기록부 로그를 센다. TerrainEditorChangeSinkTests·TerrainRectChangeStepTests가 쓴다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/RegistryEditing.h>
#include <EditorBackend/Transactions/StructuralStep.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Terrain/Edit/TerrainEditLayerData.h>
#include <TerrainEditor/TerrainEditorChangeSink.h>
#include <TerrainEditor/TerrainRectChangeStep.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/World.h>

#include "../../../Developer/TerrainTools/Tests/TerrainEditLayerOpsTestSupport.h"

namespace rocks::test::terrain_editor {

using namespace terrain_edit_layer_ops;

// 지형 에디터 로그(category "TerrainEditor")와 기록부 로그(category "EditorBackend" — Transaction
// 밖 쓰기 Warning)의 Warning·Error 수다.
class EditorLogCounter final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        const bool editor = event.category == StringView("TerrainEditor");
        const bool backend = event.category == StringView("EditorBackend");
        if (event.level == LogLevel::Warning) {
            editorWarnings += editor ? 1u : 0u;
            backendWarnings += backend ? 1u : 0u;
        } else if (event.level == LogLevel::Error) {
            editorErrors += editor ? 1u : 0u;
            backendErrors += backend ? 1u : 0u;
        }

        return Result<void>::Success();
    }

    uint32 editorWarnings = 0;
    uint32 editorErrors = 0;
    uint32 backendWarnings = 0;
    uint32 backendErrors = 0;
};

// 편집 기반을 얹은 지형 장면이다(소멸: 편집 기반 → 장면 → 로그 수). counter는 장면 로그 체계보다
// 오래 살도록 먼저 둔다.
struct EditorScene {
    // settings는 World 설정 문맥이다(없으면 nullptr — 프로젝트 설정 기본값, 장면보다 오래 산다).
    explicit EditorScene(usize layerCount = OpsLayerCount, bool painted = false,
                         bool withRegion = false,
                         rocks::config::ConfigContext* settings = nullptr) noexcept
        : scene(layerCount, painted, withRegion, true, settings) {
        if (!scene.ready || !scene.logs.logs.AddSink(counter)) {
            return;
        }

        World& world = scene.GetWorld();
        auto made = UniquePtr<editor::RegistryEditing>::TryMake(allocator, failing, world.Objects(),
                                                                world.Access());
        if (!made) {
            return;
        }

        editing = Move(made.Value());
        ready = editing->Start().IsOk();
    }

    World& GetWorld() noexcept {
        return scene.GetWorld();
    }

    editor::TransactionHistory& History() noexcept {
        return editing->History();
    }

    uint32 EditorWarnings() noexcept {
        (void)scene.logs.logs.Pump();
        return counter.editorWarnings;
    }

    uint32 EditorErrors() noexcept {
        (void)scene.logs.logs.Pump();
        return counter.editorErrors;
    }

    uint32 BackendWarnings() noexcept {
        (void)scene.logs.logs.Pump();
        return counter.backendWarnings;
    }

    // layer(OpsLayerGuid(layer))에 rect를 value 높이로 쓴다(sink로 기록).
    Result<void> WriteHeights(TerrainChangeSink& sink, usize layer, const TerrainVertexRect& rect,
                              uint16 value) noexcept {
        Array<uint16> values(allocator);
        const usize count = static_cast<usize>(rect.max.x - rect.min.x + 1) *
                            static_cast<usize>(rect.max.y - rect.min.y + 1);
        if (auto resized = values.TryResize(count); !resized) {
            return resized;
        }

        for (uint16& height : values) {
            height = value;
        }

        auto edit = TerrainWorldEdit::Open(GetWorld(), OpsTerrainGuid(), sink);
        if (!edit) {
            return Result<void>::Failure(edit.Error());
        }

        auto written = edit.Value().Data().WriteHeights(OpsLayerGuid(layer), rect, values.View());
        return written ? Result<void>::Success() : Result<void>::Failure(written.Error());
    }

    // layer의 layerInfo weight를 rect에 value로 쓴다(sink로 기록).
    Result<void> WriteWeights(TerrainChangeSink& sink, usize layer, const AssetId& layerInfo,
                              const TerrainVertexRect& rect, uint8 value) noexcept {
        Array<uint8> values(allocator);
        const usize count = static_cast<usize>(rect.max.x - rect.min.x + 1) *
                            static_cast<usize>(rect.max.y - rect.min.y + 1);
        if (auto resized = values.TryResize(count); !resized) {
            return resized;
        }

        for (uint8& weight : values) {
            weight = value;
        }

        auto edit = TerrainWorldEdit::Open(GetWorld(), OpsTerrainGuid(), sink);
        if (!edit) {
            return Result<void>::Failure(edit.Error());
        }

        auto written =
            edit.Value().Data().WriteWeights(OpsLayerGuid(layer), layerInfo, rect, values.View());
        return written ? Result<void>::Success() : Result<void>::Failure(written.Error());
    }

    EditorLogCounter counter;
    OpsScene scene;
    SystemAllocator allocator;
    // 편집 기반의 할당이다. 시험이 실패를 넣을 수 있다.
    NFailAllocator failing{allocator};
    UniquePtr<editor::RegistryEditing> editing;
    bool ready = false;
};

// 두 항목의 평면이 byte 단위로 같은지다(weight 평면 순서 포함).
inline bool SameEntry(const TerrainEditLayerData& left,
                      const TerrainEditLayerData& right) noexcept {
    if (left.layerGuid != right.layerGuid || left.heights.Size() != right.heights.Size() ||
        left.heightAlpha.Size() != right.heightAlpha.Size() ||
        left.weights.Size() != right.weights.Size()) {
        return false;
    }

    for (usize index = 0; index < left.heights.Size(); ++index) {
        if (left.heights[index] != right.heights[index]) {
            return false;
        }
    }

    for (usize index = 0; index < left.heightAlpha.Size(); ++index) {
        if (left.heightAlpha[index] != right.heightAlpha[index]) {
            return false;
        }
    }

    for (usize plane = 0; plane < left.weights.Size(); ++plane) {
        const TerrainEditLayerWeights& a = left.weights[plane];
        const TerrainEditLayerWeights& b = right.weights[plane];
        if (a.layerInfo != b.layerInfo || a.weights.Size() != b.weights.Size() ||
            a.alpha.Size() != b.alpha.Size()) {
            return false;
        }

        for (usize index = 0; index < a.weights.Size(); ++index) {
            if (a.weights[index] != b.weights[index]) {
                return false;
            }
        }

        for (usize index = 0; index < a.alpha.Size(); ++index) {
            if (a.alpha[index] != b.alpha[index]) {
                return false;
            }
        }
    }

    return true;
}

// 단계의 패키지 기준 객체를 모은다.
class AnchorCollector final : public editor::PackageAnchorVisitor {
public:
    void Visit(ObjectHandle anchor) noexcept override {
        CHECK(anchors.TryPushBack(anchor));
    }

    SystemAllocator allocator;
    Array<ObjectHandle> anchors{allocator};
};

} // namespace rocks::test::terrain_editor

#endif // ROCKS_WITH_EDITOR_DATA
