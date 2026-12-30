#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Object/AssetId.h>
#include <UiFramework/Layout/StackPanel.h>

namespace rocks::ui {

class Button;
class EditableTextBox;
class Frame;

} // namespace rocks::ui

namespace rocks::editor {

// 머리 줄의 재료다. delegate는 배경 레이어에서 쓰지 않는다.
struct MaterialLayerHeaderArgs {
    // 이 레이어가 든 스택을 가리는 값이다. 견주기만 한다.
    const void* stack = nullptr;
    Guid layerId{};
    StringView name{};
    bool isBackground = false;
    bool isVisible = true;
    // 부모와 이어졌는가다. 끊는 단추는 이때만 있다.
    bool isLinked = false;
    bool isReadOnly = false;
    // 작은 썸네일로 보일 함수다. null이면 그 자리가 비고, 배경에는 혼합의 자리가 없다.
    AssetId layer{};
    AssetId blend{};
    // 눈 단추다. isIsolating은 Alt를 누른 채인가다(그 레이어와 배경만 보인다).
    Delegate<void(bool isIsolating)> toggleVisible{};
    // 바꾸지 못했으면 거짓이다. 그러면 칸이 앞 이름을 다시 보인다.
    Delegate<bool(StringView name)> rename{};
    Delegate<void()> unlink{};
    Delegate<void()> remove{};
    // moved 레이어를 이 레이어의 바로 위나 바로 아래에 끼운다.
    Delegate<void(Guid moved, bool isAbove)> drop{};
};

// 레이어 묶음의 머리 줄이다(Docs/Design/MaterialEditor 15.8절 — UE SMaterialLayersFunctionsInstance
// TreeItem의 레이어 줄): 끌기 손잡이, 눈, 썸네일 둘, 이름 칸, Unlink, 지우기. 배경은 썸네일과
// 이름만 있다. 손잡이를 끌어 다른 레이어의 줄에 놓으면 그 줄의 위나 아래에 끼운다. 들어갈 자리에
// 선이 보인다.
//
// 값은 만들 때의 것이다. 바뀌면 줄을 다시 만든다. UI 스레드 전용이다.
//
// 사용 예(묶음의 makeWholeRow):
//   auto header = MaterialLayerHeader::Make(allocator, rowUi,
//                                           {.stack = editing, .layerId = id, .name = name, ...});
class MaterialLayerHeader final : public ui::StackPanel {
    ROCKS_UI_ELEMENT(MaterialLayerHeader, ui::StackPanel)

public:
    explicit MaterialLayerHeader(Allocator& allocator) noexcept;
    ~MaterialLayerHeader() noexcept override;

    // 오류: ui.shaper 없음 InvalidArgument, 할당·부품 만들기 실패.
    static Result<SharedPtr<MaterialLayerHeader>>
    Make(Allocator& allocator, const InspectorRowUi& ui, MaterialLayerHeaderArgs&& args) noexcept;

    // 부품이다(시험·self-test). 배경에는 없다.
    const SharedPtr<ui::Button>& EyeButton() const noexcept {
        return eye_;
    }

    const SharedPtr<ui::Button>& RemoveButton() const noexcept {
        return remove_;
    }

    const SharedPtr<ui::EditableTextBox>& NameBox() const noexcept {
        return nameBox_;
    }

    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;
    ui::PointerReply OnDragDetected(const ui::PointerEvent& event) noexcept override;
    ui::DragOverReply OnDragOver(const ui::DragEvent& event) noexcept override;
    void OnDragLeave(const ui::DragEvent& event) noexcept override;
    bool OnDrop(const ui::DragEvent& event) noexcept override;
    Result<void> OnPaintOverlay(ui::PaintList& list, int32 layer) const noexcept override;

private:
    // 놓을 자리다.
    enum class DropSide : uint8 {
        None,
        Above,
        Below,
    };

    Result<void> Build(const InspectorRowUi& ui) noexcept;
    Result<void> AddHandle() noexcept;
    Result<void> AddThumbnail(const InspectorRowUi& ui, AssetId function) noexcept;
    Result<void> AddName(const InspectorRowUi& ui) noexcept;
    Result<void> AddButtons(const InspectorRowUi& ui) noexcept;
    // event가 끄는 레이어를 놓을 자리다. 받을 수 없으면 None이다.
    DropSide SideAt(const ui::DragEvent& event) const noexcept;
    void SetSide(DropSide side) noexcept;

    Allocator& allocator_;
    MaterialLayerHeaderArgs args_{};
    SharedPtr<ui::TextShaper> shaper_;
    String name_;
    SharedPtr<ui::Frame> handle_;
    SharedPtr<ui::Button> eye_;
    SharedPtr<ui::Button> remove_;
    SharedPtr<ui::EditableTextBox> nameBox_;
    DropSide side_ = DropSide::None;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
