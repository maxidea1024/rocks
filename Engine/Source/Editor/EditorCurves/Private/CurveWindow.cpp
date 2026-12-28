#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "CurveWindow.h"

#include "EditorCurvesLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <Inspector/InspectorValueEditors.h>
#include <Localization/Loc.h>
#include <ToolElements/Curves/CurveKeyFields.h>
#include <ToolElements/Curves/CurveView.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Layout/StackPanel.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral FloatTitle =
    Loc("CurveWindow.FloatTitle", "{Name} - Internal Curve Editor",
        {.note = "Window title. {Name} is the property that holds the curve."});
constexpr TextLiteral VectorTitle =
    Loc("CurveWindow.VectorTitle", "{Name} - Internal Vector Curve Editor",
        {.note = "Window title. {Name} is the property that holds the curves."});
constexpr TextLiteral ColorTitle =
    Loc("CurveWindow.ColorTitle", "{Name} - Internal Color Curve Editor",
        {.note = "Window title. {Name} is the property that holds the curves."});

// UE의 FVector2D(800, 500)이다.
constexpr Vec2 CurveWindowSize{800, 500};
// 시간·값 칸 둘레의 여백이다(왼쪽·위·오른쪽·아래).
constexpr Vec4 FieldsPadding{8, 6, 8, 6};

constexpr Guid ForwardedCommands[] = {GenericUndoCommand, GenericRedoCommand};

} // namespace

CurveWindow::CurveWindow(Allocator& allocator, SharedPtr<CurveBinding> binding) noexcept
    : allocator_(allocator), binding_(Move(binding)), window_(allocator) {
}

Result<void> CurveWindow::Open(const ui::Element& element, Vec2 at,
                               const InspectorUiContext& ui) noexcept {
    if (window_.IsOpen()) {
        window_.Reveal();
        return Result<void>::Success();
    }

    // 새 창은 늘 처음 보기로 연다(UE도 창의 보기를 기억하지 않는다).
    binding_->windowState = {.showsGradient = true};
    auto content = MakeContent(ui);
    if (!content) {
        Forget();
        return Result<void>::Failure(content.Error());
    }

    const bool resizable = binding_->IsColor();
    ui::ChildWindowRequest request{};
    request.title = Title();
    request.size = CurveWindowSize;
    request.resizable = resizable;
    request.maximizable = resizable;
    request.beside = at;
    request.onClosed = Delegate<void()>::CreateLambda([this]() noexcept { Forget(); });
    if (auto opened = window_.Open(element, Move(request), content.Value()); !opened) {
        Forget();
        return opened;
    }

    // 단축키가 없어도 창은 쓸 수 있다.
    if (auto forwarded = window_.ForwardCommands(element, ForwardedCommands); !forwarded) {
        Log::Warning(LogEditorCurves, "The curve window could not use the undo keys ({Error})",
                     ErrorCodeName(forwarded.Error()));
    }

    return Result<void>::Success();
}

void CurveWindow::Close() noexcept {
    window_.Close();
    Forget();
}

void CurveWindow::Forget() noexcept {
    fields_.Reset();
    pane_.Reset();
}

Text CurveWindow::Title() const noexcept {
    const TextLiteral& title = binding_->IsColor()      ? ColorTitle
                               : binding_->Count() == 1 ? FloatTitle
                                                        : VectorTitle;
    return Text::Format(title, {{"Name", binding_->PropertyName().Clone()}});
}

Result<SharedPtr<ui::Element>> CurveWindow::MakeContent(const InspectorUiContext& ui) noexcept {
    using Content = Result<SharedPtr<ui::Element>>;
    // 메뉴와 색 고르기 창이 붙는 층이다.
    auto root = SharedPtr<ui::Overlay>::TryMake(allocator_, allocator_);
    auto panel = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto header = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto column =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    auto pane =
        SharedPtr<CurvePane>::TryMake(allocator_, allocator_, ui.shaper, ui.platform, binding_);
    auto fields =
        SharedPtr<ui::CurveKeyFields>::TryMake(allocator_, allocator_, ui.shaper, ui.platform);
    if (!root || !panel || !header || !column || !pane || !fields) {
        return Content::Failure(ErrorCode::OutOfMemory);
    }

    auto built = pane.Value()->Initialize({.fontSize = ui.fontSize, .isWindow = true});
    if (built) {
        built = fields.Value()->Initialize(pane.Value()->View(), ui.fontSize);
    }

    if (built) {
        built = header.Value()->SetStyleBrush(ui::StyleBrush::None());
    }

    if (built) {
        built = header.Value()->SetPadding(FieldsPadding);
    }

    if (built) {
        header.Value()->SetContentAlignment(ui::StackAlignment::Start, ui::StackAlignment::Center);
        built = header.Value()->TryAddChild(fields.Value());
    }

    if (built) {
        built = column.Value()->TryAddSlot(header.Value(), ui::Auto);
    }

    if (built) {
        built = column.Value()->TryAddSlot(pane.Value(), ui::Fill(1));
    }

    if (built) {
        built = panel.Value()->SetStyleBrush(ui::StyleBrush::Color(ui::ThemeSlot::Panel));
    }

    if (built) {
        built = panel.Value()->TryAddChild(column.Value());
    }

    if (built) {
        built = root.Value()->TryAddChild(panel.Value());
    }

    if (!built) {
        return Content::Failure(built.Error());
    }

    pane_ = Move(pane.Value());
    fields_ = Move(fields.Value());
    return Content::Success(root.Value());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
