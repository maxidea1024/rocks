#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <UiFramework/Layout/Frame.h>

namespace rocks::ui {

class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

struct MaterialParameterGroupHandleArgs {
    // 이 묶음이 든 탭을 가리는 값이다. 견주기만 한다.
    const void* tab = nullptr;
    StringView group{};
    SharedPtr<ui::TextShaper> shaper;
    // 끌거나 놓으려 할 때마다 묻는다.
    Delegate<bool()> isReadOnly{};
    // moved 묶음을 이 묶음의 바로 위나 바로 아래에 끼운다.
    Delegate<void(StringView moved, bool isAbove)> drop{};
};

// Parameters 탭의 묶음 머리에 있는 끌기 손잡이다(Docs/Design/MaterialEditor MED115). 손잡이를 다른
// 묶음의 머리 줄에 놓으면 그 줄의 위나 아래에 끼운다. 들어갈 자리에 선이 보인다.
//
// 범주 행의 머리 내용으로 쓴다. 행은 끌기를 머리 내용에 넘기므로 줄 어디에 놓아도 된다. 위와
// 아래를 가르는 것도, 선을 긋는 것도 줄(부모)의 크기다. UI 스레드 전용이다.
//
// 사용 예(layout.SetCategoryHeader의 공장):
//   auto handle = MaterialParameterGroupHandle::Make(allocator, {.tab = this, .group = name, ...});
class MaterialParameterGroupHandle final : public ui::Frame {
    ROCKS_UI_ELEMENT(MaterialParameterGroupHandle, ui::Frame)

public:
    explicit MaterialParameterGroupHandle(Allocator& allocator) noexcept;
    ~MaterialParameterGroupHandle() noexcept override;

    // 오류: shaper 없음 InvalidArgument, 할당·부품 만들기 실패.
    static Result<SharedPtr<MaterialParameterGroupHandle>>
    Make(Allocator& allocator, MaterialParameterGroupHandleArgs&& args) noexcept;

    // 잡는 그림이다(시험·self-check).
    const SharedPtr<ui::Frame>& Grip() const noexcept {
        return grip_;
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

    Result<void> Build() noexcept;
    bool IsReadOnly() const noexcept;
    // 이 손잡이가 든 줄이다. 붙기 전이면 자기 자리다.
    const ui::Geometry& RowGeometry() const noexcept;
    // event가 끄는 묶음을 놓을 자리다. 받을 수 없으면 None이다.
    DropSide SideAt(const ui::DragEvent& event) const noexcept;
    void SetSide(DropSide side) noexcept;

    Allocator& allocator_;
    MaterialParameterGroupHandleArgs args_{};
    String group_;
    SharedPtr<ui::Frame> grip_;
    DropSide side_ = DropSide::None;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
