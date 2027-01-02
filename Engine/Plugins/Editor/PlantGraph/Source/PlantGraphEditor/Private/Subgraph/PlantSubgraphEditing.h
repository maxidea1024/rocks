#pragma once

#include "../Instance/PlantOverrideEditing.h"

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <EditorBackend/GraphEditing/GraphNodePlace.h>

namespace rocks::nodegraph {

class GraphCommandList;

} // namespace rocks::nodegraph

namespace rocks::editor {

class EditDocument;
class EditorAssetSession;
class GraphSessionModel;

} // namespace rocks::editor

namespace rocks::plant {

class PlantGraphNodeRegistry;
class PlantSubgraphPins;
struct PlantSubgraphSettings;

// 고른 Subgraph 노드에서 바꾼 값을 읽고 고친다(Docs/Design/Foliage 21.10절).
//
// 사용 예:
//   editing.Connect({...});
//   editing.Show(place);
//   if (editing.Poll() == PlantOverrideEditing::Seen::Rows) { ... }   // 프레임마다
class PlantSubgraphEditing final : public PlantOverrideEditing {
public:
    // 가리키는 것은 Release까지 산다.
    struct Args {
        SharedPtr<editor::GraphSessionModel> model{};
        editor::EditorAssetSession* assets = nullptr;
        editor::EditDocument* document = nullptr;
        const PlantGraphNodeRegistry* nodes = nullptr;
        PlantSubgraphPins* pins = nullptr;
    };

    explicit PlantSubgraphEditing(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    void Connect(Args&& args) noexcept;
    // 끌던 값은 되돌린다. 두 번 불러도 된다.
    void Release() noexcept;

    // 고칠 노드를 정한다. 다른 노드에서 끌던 값은 되돌린다.
    void Show(const editor::GraphNodePlace& place) noexcept;

    bool CanEdit() const noexcept override;
    Result<void> ReadValues(const ValuesReader& reader) const noexcept override;
    Result<void> SetNumber(const Guid& id, PlantParameterType type,
                           double number) noexcept override;
    Result<void> SetObject(const Guid& id, PlantParameterType type,
                           AssetId asset) noexcept override;
    Result<void> Remove(const Guid& id, const TextLiteral& title) noexcept override;
    void BeginDrag(const Guid& id, PlantParameterType type, double number) noexcept override;
    void EndDrag(double number) noexcept override;
    void CancelDrag() noexcept override;
    bool IsDragging() const noexcept override {
        return isDragging_;
    }

    // 앞의 Poll 뒤로 바뀐 것이다. 필요하면 그래프의 패키지를 연다.
    Seen Poll() noexcept;
    bool NeedsPoll() const noexcept;

private:
    using Edit = Delegate<Result<bool>(Array<PlantParameterOverride>& overrides)>;

    // 오류: 놓은 뒤 NotReady, 노드가 없어졌으면 NotFound, 읽기의 오류.
    Result<void> Load(PlantSubgraphSettings& out) const noexcept;
    Result<void> Change(const TextLiteral& title, const Edit& edit) noexcept;
    Result<void> Put(const PlantParameterOverride& value) noexcept;

    Allocator& allocator_;
    Args args_{};
    editor::GraphNodePlace place_{};
    // 끄는 값이다.
    Guid draggedId_{};
    PlantParameterType draggedType_ = PlantParameterType::Number;
    bool isDragging_ = false;
    uint64 seenRevision_ = 0;
    uint64 seenGraphs_ = 0;
    ContentHash seenRows_{};
    ContentHash seenValues_{};
};

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
