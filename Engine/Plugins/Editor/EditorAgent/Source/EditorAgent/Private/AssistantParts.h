#pragma once

#include "AssistantMenu.h"

#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Styles/ButtonStyle.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiCore/Styles/GlassStyle.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Layout/StackPanel.h>

namespace rocks::ui {

class Button;
class EditableTextBox;
class Element;
class Frame;
class HorizontalStack;
class RichText;
class SizeBox;
class TextLabel;
class TextShaper;
class UiRenderer;
class VerticalStack;

} // namespace rocks::ui

namespace rocks::editor {

class AssistantPictureButton;

// Assistant 창의 요소를 짓는다. 첫 오류를 기억하고, 그 뒤의 부름은 아무 일도 하지 않고 nullptr을
// 돌려준다. nullptr을 받아도 되므로 하나하나 확인하지 않고 끝에서 Take로 한 번만 본다.
//
// 게임 스레드 전용이다.
//
// 사용 예:
//   auto row = parts.Row(6);
//   parts.Add(row, parts.Icon(assistant_icons::Clock));
//   parts.Add(row, parts.Label(title, AssistantStyle::Body()), ui::Fill(1));
//   return parts.Take();
class AssistantParts final {
public:
    using Click = Delegate<void()>;

    AssistantParts(Allocator& allocator, SharedPtr<ui::TextShaper> shaper, ui::Platform platform,
                   ui::UiRenderer* renderer = nullptr) noexcept;
    ~AssistantParts() noexcept;
    AssistantParts(const AssistantParts&) = delete;
    AssistantParts& operator=(const AssistantParts&) = delete;

    Allocator& GetAllocator() const noexcept {
        return allocator_;
    }

    const SharedPtr<ui::TextShaper>& Shaper() const noexcept {
        return shaper_;
    }

    const ui::Platform& GetPlatform() const noexcept {
        return platform_;
    }

    // 떠 있는 것들이 유리인지다(1.12절). 이미 만든 것은 ApplyLook으로 다시 맞춘다. 메뉴는 열 때
    // 본다.
    void SetGlass(bool glass) noexcept {
        glass_ = glass;
    }

    bool IsGlass() const noexcept {
        return glass_;
    }

    // 떠 있는 상자 하나를 지금 모양에 맞춘다. glass는 유리일 때의 것이다.
    void ApplyLook(ui::Frame& frame, const ui::GlassStyle& glass) noexcept;

    // 누르면 크게 보이는 작은 그림이다. file은 그림 파일의 내용이다. 화면이 없거나 읽지 못하면
    // nullptr이고 오류로 기억하지 않는다.
    SharedPtr<AssistantPictureButton> Picture(Span<const uint8> file, Vec2 maxSize) noexcept;

    // 실패면 기억한다. 지금까지 실패가 없었으면 참이다.
    bool Check(Result<void> result) noexcept;

    bool IsGood() const noexcept {
        return good_;
    }

    // 기억한 결과를 꺼낸다. 다음부터는 새로 센다.
    Result<void> Take() noexcept;

    // T를 만든다. T의 생성자는 allocator를 첫 인자로 받는다.
    template <typename T, typename... Args>
    SharedPtr<T> Make(Args&&... args) noexcept {
        if (!good_) {
            return {};
        }

        auto made = SharedPtr<T>::TryMake(allocator_, allocator_, static_cast<Args&&>(args)...);
        if (!made) {
            Fail(made.Error());
            return {};
        }

        return static_cast<SharedPtr<T>&&>(made.Value());
    }

    // ---- 배치 ----

    SharedPtr<ui::VerticalStack> Column(float spacing = 0) noexcept;
    SharedPtr<ui::HorizontalStack> Row(float spacing = 0) noexcept;
    void Add(const SharedPtr<ui::StackPanel>& stack, const SharedPtr<ui::Element>& child,
             const ui::StackSlot& slot = {}) noexcept;
    // 높이 height의 mark를 text의 첫 줄과 나란히 놓는다(세로 가운데). text가 여러 줄이어도 mark는
    // 첫 줄에 있다. 여백까지 감싼 것을 돌려준다. 숨기려면 이것을 숨긴다.
    SharedPtr<ui::Frame> AddBeside(const SharedPtr<ui::StackPanel>& row,
                                   const SharedPtr<ui::Element>& mark, float height,
                                   const SharedPtr<ui::TextLabel>& text) noexcept;
    SharedPtr<ui::Frame> Box(const ui::StyleBrush& brush, Vec4 padding,
                             const SharedPtr<ui::Element>& child) noexcept;
    // 여백만 준다.
    SharedPtr<ui::Frame> Pad(Vec4 padding, const SharedPtr<ui::Element>& child) noexcept;
    // 0이면 내용의 크기다. 폭에 맞춰 높이가 바뀌는 글은 넣지 않는다.
    SharedPtr<ui::SizeBox> Sized(float width, float height,
                                 const SharedPtr<ui::Element>& child) noexcept;
    // 높이 1의 가로선이다.
    SharedPtr<ui::Frame> Line() noexcept;

    // ---- 글 ----

    // 한 줄이다. 넘치면 말줄임표로 줄이고 툴팁에 전체를 보인다.
    SharedPtr<ui::TextLabel> Label(const Text& text, const ui::FontStyle& font,
                                   ui::ColorRef color) noexcept;
    // 폭에 맞춰 줄을 바꾼다.
    SharedPtr<ui::TextLabel> Paragraph(const Text& text, const ui::FontStyle& font,
                                       ui::ColorRef color) noexcept;
    // paragraph를 lines줄까지만 보인다. 넘치면 마지막 줄을 말줄임표로 줄이고 툴팁에 전체를 보인다.
    // paragraph는 Paragraph가 font로 만든 것이고, 높이는 minHeight보다 작지 않다.
    SharedPtr<ui::SizeBox> Limited(const SharedPtr<ui::TextLabel>& paragraph,
                                   const ui::FontStyle& font, uint32 lines,
                                   float minHeight = 0) noexcept;
    // 한 줄 입력 칸이다. hint는 비었을 때 흐리게 보인다.
    SharedPtr<ui::EditableTextBox> TextBox(const Text& hint) noexcept;
    // 줄을 바꾸고 마우스로 골라 복사할 수 있다. text는 꾸밈이 없는 글이다.
    SharedPtr<ui::RichText> Selectable(StringView text, const ui::FontStyle& font,
                                       ui::ColorRef color) noexcept;
    // 고정폭의 고를 수 있는 글이다. JSON이면 구문 색을 입힌다.
    SharedPtr<ui::RichText> Code(StringView text) noexcept;
    void SetSelectable(const SharedPtr<ui::RichText>& target, StringView text) noexcept;
    // Label이나 Paragraph가 만든 것의 글을 바꾼다. font는 만들 때의 것이다.
    void SetText(const SharedPtr<ui::TextLabel>& label, const Text& text,
                 const ui::FontStyle& font) noexcept;

    // ---- 그림과 단추 ----

    SharedPtr<ui::Frame> Icon(ui::VectorImageKey key, float size, ui::ColorRef color) noexcept;
    void SetIcon(const SharedPtr<ui::Frame>& icon, ui::VectorImageKey key, float size,
                 ui::ColorRef color) noexcept;
    // 일하는 중임을 보이는 도는 표시다.
    SharedPtr<ui::Element> Spinner(float size) noexcept;
    // name은 툴팁이고 낭독기가 읽는 이름이다.
    SharedPtr<ui::Button> IconButton(ui::VectorImageKey key, float iconSize, float buttonSize,
                                     const Text& name, Click&& onClicked) noexcept;
    SharedPtr<ui::Button> TextButton(const Text& text, bool primary, Click&& onClicked) noexcept;
    // 내용을 직접 주는 단추다.
    SharedPtr<ui::Button> ButtonOf(const SharedPtr<ui::Element>& content,
                                   const ui::ButtonStyle& style, Click&& onClicked) noexcept;
    void ToolTip(const SharedPtr<ui::Element>& target, const Text& text) noexcept;
    void Name(const SharedPtr<ui::Element>& target, const Text& name) noexcept;

    // ---- 메뉴 ----

    // 누르면 메뉴가 열리는 단추다. fill은 열 때마다 불린다.
    SharedPtr<AssistantMenu> MenuButton(const SharedPtr<ui::Element>& content,
                                        const ui::ButtonStyle& style, ui::MenuPlacement placement,
                                        bool checksAtEnd, ui::MenuFill&& fill) noexcept;
    // 마우스 자리에 여는 메뉴의 닻이다. 화면에는 보이지 않는다.
    SharedPtr<AssistantMenu> ContextMenu(ui::MenuFill&& fill) noexcept;

private:
    void Fail(ErrorCode error) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    ui::Platform platform_;
    ui::UiRenderer* renderer_;
    ErrorCode error_{};
    bool good_ = true;
    bool glass_ = false;
};

} // namespace rocks::editor
