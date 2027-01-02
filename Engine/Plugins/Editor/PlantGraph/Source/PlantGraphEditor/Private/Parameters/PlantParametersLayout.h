#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <PlantGraph/Parameters/PlantGraphParameter.h>

namespace rocks::editor {

class EditorAssetSession;
class GraphCanvas;
class GraphSessionModel;

} // namespace rocks::editor

namespace rocks::ui {

class Element;
struct VectorImageKey;

} // namespace rocks::ui

namespace rocks::plant {

class PlantGraphNodeRegistry;
class PlantParameterEditing;

// Parameters 탭의 내용이다(Docs/Design/Foliage 21.9절): 밖으로 낸 값마다 이름, 기본값, 범위와 넣을
// 곳을 고친다. 그래프 에셋을 보이는 Inspector의 배치다.
//
// 수명: SharedPtr로 만든다. 줄은 약하게 잡는다. Stop 뒤에는 아무 일도 하지 않는다.
//
// 사용 예:
//   layouts[0] = {.type = TypeIdOf<PlantGraph>(), .customize = ...Customize...};
//   layout->Start({...});
class PlantParametersLayout final : public EnableSharedFromThis<PlantParametersLayout> {
public:
    struct Args {
        editor::EditorAssetSession* assets = nullptr;
        const PlantGraphNodeRegistry* nodes = nullptr;
        PlantParameterEditing* editing = nullptr;
        SharedPtr<editor::GraphSessionModel> model;
        WeakPtr<editor::GraphCanvas> canvas;
    };

    explicit PlantParametersLayout(Allocator& allocator) noexcept;

    void Start(Args&& args) noexcept;
    void Stop() noexcept;

    Result<void> Customize(editor::InspectorLayoutBuilder& layout) noexcept;

    // 값의 목록이 바뀐 뒤 줄을 다시 짓게 한다.
    void Refresh() const noexcept {
        refresh_.Request();
    }

    // id 값의 이름을 바꾼다. 빈 이름과 겹치는 이름은 problem에 까닭을 적고 거짓이다.
    bool CanRename(const Guid& id, StringView name, Text& problem) const noexcept;
    void Rename(const Guid& id, StringView name) noexcept;
    String NameOf(const Guid& id) const noexcept;
    bool CanEdit() const noexcept;

private:
    using Made = Result<SharedPtr<ui::Element>>;

    // 줄 하나를 지을 때의 값이다. index는 목록의 자리다.
    struct Row {
        editor::InspectorLayoutBuilder& layout;
        StringView category;
        const PlantGraphParameter& parameter;
        usize index;
    };

    Result<void> AddParameter(const Row& row, usize count) noexcept;
    Result<void> AddTarget(const Row& row, StringView parent, usize target) noexcept;
    Result<Text> DescribeTarget(const PlantParameterTarget& target) const noexcept;
    Made MakeEmptyNote(Allocator& allocator) noexcept;
    Made MakeNameCell(Allocator& allocator, const Guid& id) noexcept;
    Made MakeToggleCell(Allocator& allocator, const Guid& id) noexcept;
    Made MakeTargetCell(Allocator& allocator, const Guid& id, usize at) noexcept;
    Made MakeIconButton(Allocator& allocator, const ui::VectorImageKey& icon,
                        const TextLiteral& toolTip, Delegate<void()>&& run) noexcept;
    bool AcceptsAsset(PlantParameterType type, AssetId asset) const noexcept;
    bool IsOn(const Guid& id) const noexcept;
    void SetOn(const Guid& id, bool isOn) noexcept;
    void Remove(const Guid& id) noexcept;
    void MoveBy(const Guid& id, bool isUp) noexcept;
    void Disconnect(const Guid& id, usize target) noexcept;
    void GoToTarget(const Guid& id, usize target) const noexcept;

    Allocator& allocator_;
    Args args_{};
    editor::InspectorRowUi rowUi_{};
    editor::InspectorRefreshRequest refresh_;
};

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
