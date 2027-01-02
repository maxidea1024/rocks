#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <GraphView/GraphDropSpot.h>
#include <Object/AssetId.h>
#include <UiCore/DragOverReply.h>

namespace rocks::nodegraph {

class GraphCommandList;

} // namespace rocks::nodegraph

namespace rocks::ui {

class DragOperation;
struct DragEvent;

} // namespace rocks::ui

namespace rocks::editor {

class AssetDragOperation;
class EditorAssetSession;
class GraphCanvas;
class GraphViewModel;

} // namespace rocks::editor

namespace rocks::plant {

class PlantGraphNodeRegistry;
class PlantSubgraphPins;

// 놓기를 받을 창의 재료다. 가리키는 것은 Stop까지 산다.
struct PlantGraphDropArgs {
    SharedPtr<editor::GraphViewModel> model{};
    WeakPtr<editor::GraphCanvas> canvas{};
    editor::EditorAssetSession* assets = nullptr;
    const PlantGraphNodeRegistry* nodes = nullptr;
    PlantSubgraphPins* pins = nullptr;
    // 고치는 그래프다.
    AssetId self{};
};

// Asset Browser의 식물 그래프를 캔버스의 빈 곳에 끌어 놓기다(Docs/Design/Foliage 21.10절).
// 그래프마다 Subgraph 노드가 하나씩 생기고 모두 되돌리기 하나다. 식물 그래프가 아니거나 고치는
// 그래프를 다시 쓰게 되면 받지 않고 까닭을 끌기 표시에 적는다.
//
// 사용 예(창의 캔버스 처리기):
//   canvas->SetDropHandler({.over = ... return drop.Judge(event); ...,
//                           .drop = ... return drop.Drop(spot, event); ...,
//                           .leave = ... drop.Leave(event); ...});
//
// UI 스레드 전용이다.
class PlantGraphDropTarget final {
public:
    explicit PlantGraphDropTarget(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    PlantGraphDropTarget(const PlantGraphDropTarget&) = delete;
    PlantGraphDropTarget& operator=(const PlantGraphDropTarget&) = delete;

    void Start(PlantGraphDropArgs&& args) noexcept;
    // 그 뒤에는 아무 연산도 받지 않는다.
    void Stop() noexcept;

    // 에셋 끌기가 아니면 Unhandled다.
    ui::DragOverReply Judge(const ui::DragEvent& event) noexcept;
    void Leave(const ui::DragEvent& event) noexcept;
    // 문서가 바뀌었으면 참이다.
    bool Drop(const editor::GraphDropSpot& spot, const ui::DragEvent& event) noexcept;

private:
    // 받지 않는 까닭이다.
    enum class Block : uint8 {
        None,
        Type,
        Circular,
        Unreadable
    };

    Block JudgeItems(const editor::AssetDragOperation& drag) noexcept;
    Block JudgeAsset(AssetId asset) noexcept;
    // from에서 Subgraph를 따라가 self에 닿는지다.
    Result<bool> ReachesSelf(AssetId from) noexcept;
    Result<void> BuildNodes(const editor::GraphDropSpot& spot,
                            const editor::AssetDragOperation& drag,
                            nodegraph::GraphCommandList& list, Array<Guid>& made) noexcept;

    Allocator& allocator_;
    PlantGraphDropArgs args_{};
    // 앞의 판정이다. 같은 끌기와 같은 에셋 목록이면 그래프를 다시 걷지 않는다.
    WeakPtr<ui::DragOperation> judgedDrag_;
    uint64 judgedRevision_ = 0;
    Block judged_ = Block::None;
};

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
