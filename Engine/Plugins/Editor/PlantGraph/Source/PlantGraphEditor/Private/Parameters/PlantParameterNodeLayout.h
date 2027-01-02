#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <PlantGraphTools/Parameters/PlantParameterField.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

class GraphNodeEditing;
class GraphSessionModel;
struct GraphNodePlace;

} // namespace rocks::editor

namespace rocks::ui {

class ComboButton;
class Element;

} // namespace rocks::ui

namespace rocks::plant {

class PlantGraphNodeRegistry;
class PlantParameterEditing;

// 노드의 세부 정보에서 필드를 밖으로 내는 단추다(Docs/Design/Foliage 21.9절). 필드마다 값 칸 뒤에
// 단추를 두고, 이미 낸 필드는 칸을 끄고 넣는 값의 이름을 적는다.
//
// 수명: SharedPtr로 만든다. 메뉴와 줄은 약하게 잡는다. Stop 뒤에는 아무 일도 하지 않는다.
//
// 사용 예:
//   layouts[0] = {.type = TypeIdOf<editor::GraphNodeObject>(), .customize = ...Customize...};
//   layout->Start({...});
class PlantParameterNodeLayout final : public EnableSharedFromThis<PlantParameterNodeLayout> {
public:
    struct Args {
        EditorPackageSet* packages = nullptr;
        const PlantGraphNodeRegistry* nodes = nullptr;
        PlantParameterEditing* editing = nullptr;
        // 지금 보이는 노드를 찾는 곳이다. 세부 정보가 늦게 만들므로 물어서 얻는다.
        Delegate<const editor::GraphNodeEditing*()> shown{};
        SharedPtr<editor::GraphSessionModel> model;
        // Subgraph 노드 하나를 골랐을 때 그 그래프의 값을 바꾸는 줄이다.
        Delegate<Result<void>(editor::InspectorLayoutBuilder&, const editor::GraphNodePlace&)>
            subgraph{};
    };

    explicit PlantParameterNodeLayout(Allocator& allocator) noexcept;

    void Start(Args&& args) noexcept;
    void Stop() noexcept;

    Result<void> Customize(editor::InspectorLayoutBuilder& layout) noexcept;

    // 값의 목록이 바뀐 뒤 줄을 다시 짓게 한다.
    void Refresh() const noexcept {
        refresh_.Request();
    }

private:
    using Made = Result<SharedPtr<ui::Element>>;

    // 낼 수 있는 필드 하나의 자리다. 단추와 메뉴가 나눠 쥔다.
    struct Place {
        Guid node;
        PlantParameterField field;
    };

    using SharedPlace = SharedPtr<Place>;

    bool IsSubgraph(const Guid& node) const noexcept;
    Result<void> EditRow(editor::InspectorLayoutBuilder& layout, const Guid& node,
                         PlantParameterField&& field) noexcept;
    Made MakeButton(Allocator& allocator, const SharedPlace& place) noexcept;
    Made MakeMenu(ui::ComboButton& button, const SharedPlace& place) noexcept;
    void Expose(const Place& place) noexcept;
    void ConnectTo(const Guid& parameter, const Place& place) noexcept;

    Allocator& allocator_;
    Args args_{};
    editor::InspectorRowUi rowUi_{};
    editor::InspectorRefreshRequest refresh_;
};

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
