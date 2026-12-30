#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <GraphView/GraphDropSpot.h>
#include <Object/AssetId.h>
#include <UiCore/DragOverReply.h>

namespace rocks {

class AssetIndex;

} // namespace rocks

namespace rocks::nodegraph {

class GraphCommandList;

} // namespace rocks::nodegraph

namespace rocks::ui {

class DragOperation;
struct DragEvent;

} // namespace rocks::ui

namespace rocks::editor {

class AssetDragOperation;
class GraphViewModel;
class MaterialCallGuard;
class MaterialNodeAssets;

// 놓기를 받을 창의 재료다. 가리키는 것은 Stop까지 산다.
struct MaterialAssetDropArgs {
    SharedPtr<GraphViewModel> model{};
    MaterialNodeAssets* assets = nullptr;
    const AssetIndex* index = nullptr;
    // 고치는 함수를 다시 부르게 될 함수를 가린다(함수 창만).
    MaterialCallGuard* guard = nullptr;
    // 새 노드들을 만들었다. user는 놓은 사용자다.
    Delegate<void(Span<const Guid> nodes, uint32 user)> placed{};
    // 놓지 못한 것이 있다. 여럿이면 한 번만 부른다.
    Delegate<void(ErrorCode)> rejected{};
};

// 머티리얼 그래프에 Asset Browser의 에셋을 끌어 놓기다(Docs/Design/MaterialEditor 15.9절 — UE
// UMaterialGraphSchema::DroppedAssetsOnGraph·DroppedAssetsOnNode). 빈 곳에 놓으면 텍스처, 머티리얼
// 함수, 파라미터 컬렉션마다 그것을 넣은 노드가 하나씩 생긴다. 텍스처를 텍스처 노드에 놓으면 그
// 노드의 텍스처를 바꾼다. 놓을 수 없으면 까닭을 끌기 표시에 적는다.
//
// 사용 예(창의 캔버스 처리기):
//   canvas->SetDropHandler({.over = ... return drop_.Judge(spot, event); ...,
//                           .drop = ... return drop_.Drop(spot, event); ...,
//                           .leave = ... drop_.Leave(event); ...,
//                           .takesNodes = true});
//
// UI 스레드 전용이다.
class MaterialAssetDropTarget final {
public:
    explicit MaterialAssetDropTarget(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    MaterialAssetDropTarget(const MaterialAssetDropTarget&) = delete;
    MaterialAssetDropTarget& operator=(const MaterialAssetDropTarget&) = delete;

    // 오류: 재료가 모자람 InvalidArgument.
    Result<void> Start(MaterialAssetDropArgs&& args) noexcept;
    // 재료를 놓는다. 그 뒤에는 아무 연산도 받지 않는다.
    void Stop() noexcept;

    // spot에 놓을 수 있는지다. 에셋 끌기가 아니면 Unhandled다.
    ui::DragOverReply Judge(const GraphDropSpot& spot, const ui::DragEvent& event) noexcept;
    void Leave(const ui::DragEvent& event) noexcept;
    // 놓는다. undo 하나다. 문서가 바뀌었으면 참이다.
    bool Drop(const GraphDropSpot& spot, const ui::DragEvent& event) noexcept;

private:
    // 받지 않는 까닭이다.
    enum class Block : uint8 {
        None,
        // 넣을 수 있는 에셋이 하나도 없다.
        Type,
        // 넣을 수 있는 것이 모두 고치는 함수를 다시 부른다.
        Circular,
        // 그 노드가 받지 않는 에셋이다.
        Node,
        Unreadable
    };

    Block JudgeSpot(const GraphDropSpot& spot, const ui::DragEvent& event,
                    const AssetDragOperation& drag) noexcept;
    Block JudgeGraph(const AssetDragOperation& drag) noexcept;
    Block JudgeNode(Guid graph, Guid node, const AssetDragOperation& drag) noexcept;
    bool DropOnGraph(const GraphDropSpot& spot, const AssetDragOperation& drag,
                     uint32 user) noexcept;
    bool DropOnNode(Guid graph, Guid node, const AssetDragOperation& drag) noexcept;
    // drag의 에셋마다 노드 하나를 만드는 명령을 list에, 그 노드를 made에 담는다. 넣지 못한 것은
    // 건너뛰고 마지막 까닭을 failure에 둔다. 오류: 모델을 읽지 못함, 할당 실패.
    Result<void> BuildNodes(const GraphDropSpot& spot, const AssetDragOperation& drag,
                            nodegraph::GraphCommandList& list, Array<Guid>& made,
                            ErrorCode& failure) noexcept;
    // node의 텍스처를 asset으로 바꾸는 명령을 list에 담는다.
    Result<void> BuildTexture(Guid graph, Guid node, AssetId asset,
                              nodegraph::GraphCommandList& list) noexcept;
    void Reject(ErrorCode error) noexcept;

    Allocator& allocator_;
    MaterialAssetDropArgs args_{};
    // 빈 곳의 앞 판정이다. 같은 끌기와 같은 색인이면 함수의 호출을 다시 걷지 않는다.
    WeakPtr<ui::DragOperation> judgedDrag_;
    uint64 judgedRevision_ = 0;
    Block judged_ = Block::None;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
