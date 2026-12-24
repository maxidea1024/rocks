#include "CodeFindBar.h"

#include <ToolElements/Code/CodeEditor.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Scrolling/ScrollBar.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogCodeEditor{"ToolElements.Code"};

} // namespace

CodeEditor::CodeEditor(Allocator& allocator, SharedPtr<TextShaper> shaper,
                       Platform platform) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), platform_(platform) {
}

CodeEditor::~CodeEditor() noexcept {
    // 막대가 밖에서 붙잡혀 있어도 사라진 편집기를 부르지 않게 한다.
    if (vertical_) {
        vertical_->SetOnScrolled({});
    }

    if (horizontal_) {
        horizontal_->SetOnScrolled({});
    }

    if (find_) {
        find_->SetOnClose({});
    }
}

Result<void> CodeEditor::Initialize(const CodeView::Args& args) noexcept {
    if (view_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto view = SharedPtr<CodeView>::TryMake(allocator_, allocator_, shaper_, platform_);
    if (!view) {
        return Result<void>::Failure(view.Error());
    }

    if (auto ready = view.Value()->Initialize(args); !ready) {
        return ready;
    }

    auto find =
        SharedPtr<CodeFindBar>::TryMake(allocator_, allocator_, shaper_, platform_, view.Value());
    auto vertical = MakeBar(false);
    auto horizontal = MakeBar(true);
    if (!find || !vertical || !horizontal) {
        return Result<void>::Failure(!find       ? find.Error()
                                     : !vertical ? vertical.Error()
                                                 : horizontal.Error());
    }

    auto ready = find.Value()->Initialize(Delegate<void(uint32)>::CreateLambda(
        [this](uint32 user) noexcept { (void)OpenFind(CodeFindMode::Closed, user); }));
    if (ready) {
        ready = TryAddChild(find.Value());
    }

    if (ready) {
        ready = TryAddChild(view.Value());
    }

    if (ready) {
        ready = TryAddChild(vertical.Value());
    }

    if (ready) {
        ready = TryAddChild(horizontal.Value());
    }

    if (!ready) {
        return ready;
    }

    find_ = Move(find.Value());
    view_ = Move(view.Value());
    vertical_ = Move(vertical.Value());
    horizontal_ = Move(horizontal.Value());
    find_->SetVisibility(Visibility::Collapsed);
    return Result<void>::Success();
}

Result<SharedPtr<ScrollBar>> CodeEditor::MakeBar(bool horizontal) noexcept {
    auto bar = SharedPtr<ScrollBar>::TryMake(allocator_, allocator_);
    if (!bar) {
        return bar;
    }

    bar.Value()->SetHorizontal(horizontal);
    bar.Value()->SetVisibility(Visibility::Collapsed);
    bar.Value()->SetOnScrolled(
        Delegate<void(float)>::CreateLambda([this, horizontal](float offset) noexcept {
            if (horizontal) {
                const float width = view_->ContentWidth();
                view_->SetScrollLeft(offset * width);
            } else {
                view_->SetScrollTop(static_cast<double>(offset) * view_->ContentHeight());
            }
        }));
    return bar;
}

CodeView& CodeEditor::View() const noexcept {
    return *view_;
}

Result<void> CodeEditor::SetStyle(const CodeEditorStyle& style) noexcept {
    if (!view_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto set = view_->SetStyle(style);
    if (set) {
        find_->InvalidateLayout();
    }

    return set;
}

CodeFindMode CodeEditor::FindMode() const noexcept {
    return find_ ? find_->Mode() : CodeFindMode::Closed;
}

bool CodeEditor::OpenFind(CodeFindMode mode, uint32 user) noexcept {
    if (!find_ || (mode == CodeFindMode::Replace && view_->IsReadOnly())) {
        return false;
    }

    const bool closes = mode == CodeFindMode::Closed;
    if (closes) {
        // 접히는 칸이 초점을 쥐고 있지 않게 먼저 돌린다.
        Application* app = Application::Find(*this);
        if (app && find_->Mode() != CodeFindMode::Closed) {
            if (auto focused = app->SetFocus(user, *view_, FocusCause::Direct); !focused) {
                Log::Warning(LogCodeEditor, "The code editor could not take focus: {Error}",
                             ErrorCodeName(focused.Error()));
            }
        }
    }

    find_->SetVisibility(closes ? Visibility::Collapsed : Visibility::Visible);
    find_->SetMode(mode, user);
    InvalidateLayout();
    return true;
}

void CodeEditor::FindNext(bool forward) noexcept {
    if (find_) {
        find_->Step(forward);
    }
}

CodeFindBar& CodeEditor::FindBar() const noexcept {
    return *find_;
}

ScrollBar& CodeEditor::Bar(bool horizontal) const noexcept {
    return horizontal ? *horizontal_ : *vertical_;
}

SharedPtr<Element> CodeEditor::FocusDelegate() const noexcept {
    return view_;
}

bool CodeEditor::OnPreviewKeyChord(uint32 user, const input::InputEvent& event,
                                   KeyChord chord) noexcept {
    // 글자 칸이 Escape로 글을 되돌리기 전에 받는다(UE OnPreviewKeyDown). 조합 중이면 IME의 것이다.
    const bool plain = !chord.control && !chord.super && !chord.alt && !chord.shift;
    if (event.type == input::InputEventType::KeyDown && event.key == input::Key::Escape && plain &&
        FindMode() != CodeFindMode::Closed && !view_->IsComposing() && !find_->IsComposing()) {
        return OpenFind(CodeFindMode::Closed, user);
    }

    return Element::OnPreviewKeyChord(user, event, chord);
}

KeyReply CodeEditor::OnKeyEvent(const KeyEvent& key) noexcept {
    using input::Key;
    const KeyChord& chord = key.chord;
    if (!find_ || key.input.type != input::InputEventType::KeyDown || chord.alt) {
        return Element::OnKeyEvent(key);
    }

    const bool command = chord.control || chord.super;
    if (key.input.key == Key::F3) {
        if (command) {
            find_->FindSelected();
        } else {
            FindNext(!chord.shift);
        }

        return KeyReply::Handled();
    }

    if (!command || chord.shift) {
        return Element::OnKeyEvent(key);
    }

    CodeFindMode mode = CodeFindMode::Closed;
    switch (key.input.key) {
    case Key::F:
        mode = CodeFindMode::Find;
        break;
    case Key::H:
        mode = CodeFindMode::Replace;
        break;
    case Key::G:
        mode = CodeFindMode::GoToLine;
        break;
    default:
        return Element::OnKeyEvent(key);
    }

    return OpenFind(mode, key.user) ? KeyReply::Handled() : Element::OnKeyEvent(key);
}

Vec2 CodeEditor::ComputeDesiredSize(float) const noexcept {
    return CodeViewDefaultSize;
}

CodeEditor::Overflow CodeEditor::Measure(Vec2 area) const noexcept {
    // 한쪽 막대가 자리를 차지해 다른 쪽이 넘칠 수 있다.
    const double thickness = vertical_->GetStyle().thickness;
    const double width =
        double{view_->GutterWidth()} + view_->Style().textGap + view_->ContentWidth();
    const double height = view_->ContentHeight();
    Overflow result{.vertical = height > area.y};
    result.horizontal = width > area.x - (result.vertical ? thickness : 0.0);
    result.vertical = result.vertical || (result.horizontal && height > area.y - thickness);
    return result;
}

Result<void> CodeEditor::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!view_) {
        return Result<void>::Success();
    }

    float top = 0;
    if (find_->Mode() != CodeFindMode::Closed) {
        top = math::Min(find_->GetDesiredSize().y, geometry.size.y);
        auto placed = find_->ArrangeIfNeeded(
            GetGeometry().MakeChild({geometry.size.x, top}, {1, 0, 0, 1, 0, 0}, {}, {}));
        if (!placed) {
            return placed;
        }
    }

    // 앞 배치의 막대로 놓아 보고, 넘치는 축이 달라졌으면 다시 놓는다. 두 번째부터는 막대를 더하기만
    // 하므로 끝난다.
    const Vec2 area{geometry.size.x, geometry.size.y - top};
    const float thickness = vertical_->GetStyle().thickness;
    Vec2 size;
    for (bool again = false;; again = true) {
        size = {math::Max(0.0f, area.x - (overflow_.vertical ? thickness : 0.0f)),
                math::Max(0.0f, area.y - (overflow_.horizontal ? thickness : 0.0f))};
        auto placed =
            view_->ArrangeIfNeeded(GetGeometry().MakeChild(size, {1, 0, 0, 1, 0, top}, {}, {}));
        if (!placed) {
            return placed;
        }

        Overflow next = Measure(area);
        if (again) {
            next.vertical = next.vertical || overflow_.vertical;
            next.horizontal = next.horizontal || overflow_.horizontal;
        }

        if (next == overflow_) {
            break;
        }

        overflow_ = next;
        // 막대가 생기거나 없어져 화면 크기가 바뀐다. caret을 따라간 배치였으면 새 크기로 다시
        // 따라간다.
        view_->FollowCaretAgain();
    }

    const Vec2 shown = view_->ViewSize();
    auto placed = ArrangeBar(*vertical_, overflow_.vertical, {size.x, top}, {thickness, size.y},
                             view_->ScrollTop(), double{shown.y}, view_->ContentHeight());
    return placed ? ArrangeBar(*horizontal_, overflow_.horizontal, {0, top + size.y},
                               {size.x, thickness}, double{view_->ScrollLeft()}, double{shown.x},
                               double{view_->ContentWidth()})
                  : Move(placed);
}

Result<void> CodeEditor::ArrangeBar(ScrollBar& bar, bool visible, Vec2 at, Vec2 size, double offset,
                                    double view, double content) noexcept {
    bar.SetVisibility(visible ? Visibility::Visible : Visibility::Collapsed);
    if (!visible || content <= 0) {
        return Result<void>::Success();
    }

    if (auto set = bar.SetState(static_cast<float>(offset / content),
                                static_cast<float>(math::Min(1.0, view / content)));
        !set) {
        return set;
    }

    return bar.ArrangeIfNeeded(GetGeometry().MakeChild(size, {1, 0, 0, 1, at.x, at.y}, {}, {}));
}

} // namespace rocks::ui
