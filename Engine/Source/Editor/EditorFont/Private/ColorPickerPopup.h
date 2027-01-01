#pragma once

#include <Core/Delegate.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks::ui {

class ColorPicker;
class Element;
class MenuAnchor;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 단추가 아닌 명령이 여는 색 고르기 팝업이다. 부모 요소의 보이지 않는 자식 자리에 연다. 색은 끌기를
// 놓을 때마다 넘기고, 취소하면 처음 색을 다시 넘긴다(UE와 같다).
//
// 사용 예:
//   popup_.Initialize(allocator, shaper)     // 부모를 지을 때
//   parent.TryAddSlot(popup_.Anchor(), ...);
//   popup_.Open({}, color, Delegate<void(LinearColor)>::CreateLambda([this](LinearColor chosen)
//       noexcept { Apply(chosen); }));
//   popup_.Release();                        // 색을 받는 쪽이 사라지기 전
//
// UI 스레드 전용이다.
class ColorPickerPopup final {
public:
    ColorPickerPopup() noexcept = default;
    ~ColorPickerPopup() noexcept;

    ColorPickerPopup(const ColorPickerPopup&) = delete;
    ColorPickerPopup& operator=(const ColorPickerPopup&) = delete;

    // 자리를 만든다. 오류: 두 번 AlreadyExists, 할당 실패.
    Result<void> Initialize(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    // 부모에 붙일 자리다. 크기는 0이고 누름을 받지 않는다.
    SharedPtr<ui::Element> Anchor() const noexcept;

    // 부모의 at에 연다. 이미 열려 있으면 닫고 다시 연다. 오류: 자리가 창에 붙지 않음 NotReady,
    // 선택기를 만드는 오류.
    Result<void> Open(Vec2 at, const LinearColor& color,
                      Delegate<void(LinearColor)>&& apply) noexcept;
    void Close() noexcept;
    // 닫고 더는 색을 넘기지 않는다.
    void Release() noexcept;

    // 열린 선택기다(닫혀 있으면 null — 시험).
    ui::ColorPicker* Picker() const noexcept;

private:
    Result<SharedPtr<ui::Element>> Make() noexcept;
    void OnOpenChanged(bool isOpen) noexcept;

    Allocator* allocator_ = nullptr;
    SharedPtr<ui::TextShaper> shaper_{};
    SharedPtr<ui::MenuAnchor> anchor_{};
    WeakPtr<ui::ColorPicker> picker_{};
    Delegate<void(LinearColor)> apply_{};
    LinearColor initial_{};
};

} // namespace rocks::editor
