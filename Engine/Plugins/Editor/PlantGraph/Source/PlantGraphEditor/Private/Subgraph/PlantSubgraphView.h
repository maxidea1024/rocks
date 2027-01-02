#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantGraphDropTarget.h"
#include "PlantSubgraphEditing.h"

#include <Base/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <GraphView/GraphNavigator.h>
#include <Object/AssetId.h>

namespace rocks::editor {

class AssetEditorWindow;
class EditDocument;
class EditorAssetSession;
class GraphCanvas;
class GraphSessionModel;
class InspectorLayoutBuilder;
struct GraphNodePropertyChange;

} // namespace rocks::editor

namespace rocks::plant {

class PlantGraphNavigator;
class PlantGraphNodeRegistry;
class PlantInstanceLayout;
class PlantSubgraphPins;
class PlantSubgraphPresenter;

// 그래프 창의 Subgraph에 관한 것이다(Docs/Design/Foliage 21.10절): 노드의 제목, 핀 맞추기, 값을
// 바꾸는 줄, 두 번 눌러 안쪽 그래프로 가기, Asset Browser에서 끌어 놓기.
//
// 사용 예(창):
//   if (auto started = subgraphs.Start({...}); !started) { return started; }
//   ...
//   subgraphs.Update();   // 프레임마다
//   ...
//   subgraphs.Stop();     // 세부 정보를 놓은 뒤, 캔버스에서 모델을 떼기 전
//
// UI 스레드 전용이다.
class PlantSubgraphView final {
public:
    // 가리키는 것은 Stop까지 산다.
    struct Args {
        SharedPtr<editor::GraphCanvas> canvas;
        SharedPtr<editor::GraphSessionModel> model;
        editor::EditorAssetSession* assets = nullptr;
        editor::EditDocument* document = nullptr;
        const PlantGraphNodeRegistry* nodes = nullptr;
        // 없으면 Subgraph를 두 번 눌러도 열지 않는다.
        const PlantGraphNavigator* navigator = nullptr;
        // 핀을 맞춘 것을 알리는 창이다. 없으면 알리지 않는다.
        editor::AssetEditorWindow* window = nullptr;
        // 고치는 그래프다.
        AssetId self{};
    };

    explicit PlantSubgraphView(Allocator& allocator) noexcept;
    ~PlantSubgraphView() noexcept;

    PlantSubgraphView(const PlantSubgraphView&) = delete;
    PlantSubgraphView& operator=(const PlantSubgraphView&) = delete;

    // 오류: 재료가 모자람 InvalidArgument, 할당과 캔버스 구독의 오류.
    Result<void> Start(Args&& args) noexcept;
    // 여러 번 불러도 된다.
    void Stop() noexcept;

    void Update() noexcept;
    bool NeedsFrames() const noexcept;

    // 세부 정보가 쓰려는 값에 핀을 맞춘다(GraphDetailsArgs::propertyChange). 오류: 할당 실패.
    Result<void> Adjust(editor::GraphNodePropertyChange& change) noexcept;

    // 세부 정보에 place의 Subgraph가 바꿀 수 있는 값의 줄을 더한다. 오류: 읽기와 할당의 오류.
    Result<void> AddValueRows(editor::InspectorLayoutBuilder& layout,
                              const editor::GraphNodePlace& place) noexcept;

    // 세부 정보에 보이는 Subgraph의 값이다.
    PlantOverrideEditing& Values() noexcept {
        return values_;
    }

    // 노드를 두 번 누른 것과 같다: Subgraph면 그 그래프의 창을 열고, 접은 노드면 안쪽으로, 안쪽
    // 그래프의 경계면 바깥으로 간다.
    void Enter(Guid node) noexcept;

private:
    Result<void> StartDrop() noexcept;
    void UpdatePins() noexcept;
    void UpdateValues() noexcept;

    Allocator& allocator_;
    Args args_{};
    editor::GraphNavigator graphs_;
    SharedPtr<PlantSubgraphPresenter> presenter_;
    UniquePtr<PlantSubgraphPins> pins_;
    PlantGraphDropTarget drop_;
    PlantSubgraphEditing values_;
    SharedPtr<PlantInstanceLayout> valueRows_;
    // 끌기가 끝나면 줄을 다시 짓는다.
    bool areRowsStale_ = false;
    uint64 titledRevision_ = 0;
};

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
