#include "GraphViewIcons.h"
#include "GraphViewLog.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphTitleBar.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/Breadcrumb.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/Separator.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Popups/TextToolTip.h>

// 그래프 위의 이동 줄이다(Docs/Design/NodeGraph 11.4.20절 GD-V156).
namespace rocks::editor {

namespace {

constexpr TextLiteral GraphBackText = Loc("GraphView.TitleBar.Back", "Back");
constexpr TextLiteral GraphBackToolTip =
    Loc("GraphView.TitleBar.BackToolTip",
        "Goes back to the graph shown before. Right-click to see the full history.");
constexpr TextLiteral GraphForwardText = Loc("GraphView.TitleBar.Forward", "Forward");
constexpr TextLiteral GraphForwardToolTip =
    Loc("GraphView.TitleBar.ForwardToolTip",
        "Goes forward to the graph shown next. Right-click to see the full history.");
constexpr TextLiteral GraphUnnamedDocumentText =
    Loc("GraphView.TitleBar.UnnamedDocument", "Graph",
        {.note = "First path crumb of a graph document without a name"});

// 이동 줄의 여백, 그림, 글자 크기다(논리 px — UE SGraphTitleBar와 SMaterialEditorTitleBar). 단추의
// 여백은 UE SButton의 기본 (4, 2)와 "GraphBreadcrumbButton"의 (2, 2, 4, 4)를 더한 값이다.
constexpr Vec4 TitleBarPadding{2.0f, 2.0f, 2.0f, 2.0f};
constexpr Vec2 TitleBarIconSize{20.0f, 20.0f};
constexpr Vec4 TitleBarButtonPadding{6.0f, 4.0f, 8.0f, 6.0f};
constexpr Vec2 TitleBarGlyphSize{24.0f, 24.0f};
constexpr Vec4 TitleBarGlyphPadding{10.0f, 5.0f, 10.0f, 5.0f};
constexpr float TitleBarFontSize = 14.0f;

// 도구 창의 초점은 첫 사용자의 것이다.
constexpr uint32 TitleBarUser = 0;

bool SamePlaces(Span<const GraphPlace> left, Span<const GraphPlace> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!(left[index].graph == right[index].graph) ||
            !(left[index].name.View() == right[index].name.View())) {
            return false;
        }
    }

    return true;
}

// 지금 그래프의 종류를 보이는 그림이다.
ui::StyleBrush GlyphBrush(bool isSubGraph) noexcept {
    return ui::StyleBrush::Svg(isSubGraph ? graph_icons::SubGraph : graph_icons::MainGraph,
                               TitleBarGlyphSize, ui::ThemeSlot::Foreground);
}

} // namespace

GraphTitleBar::GraphTitleBar(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), places_(allocator) {
}

GraphTitleBar::~GraphTitleBar() noexcept {
    // 메뉴와 단추의 함수가 this를 잡았다.
    if (menu_) {
        menu_->DisconnectMenu();
    }

    if (back_) {
        back_->SetOnClicked({});
        forward_->SetOnClicked({});
        trail_->SetOnCrumbClicked({});
    }
}

Result<SharedPtr<ui::Button>> GraphTitleBar::MakeButton(ui::VectorImageKey icon, const Text& name,
                                                        const Text& toolTip,
                                                        Delegate<void()>&& clicked) noexcept {
    auto image = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto button = SharedPtr<ui::Button>::TryMake(allocator_, allocator_);
    if (!image || !button) {
        return Result<SharedPtr<ui::Button>>::Failure(ErrorCode::OutOfMemory);
    }

    image.Value()->SetDesiredSize(TitleBarIconSize);
    auto ready = image.Value()->SetStyleBrush(
        ui::StyleBrush::Svg(icon, TitleBarIconSize, ui::ThemeSlot::Foreground));
    if (ready) {
        ready = button.Value()->Construct({.content = image.Value(),
                                           .style = ui::SimpleButtonStyle(),
                                           .contentPadding = TitleBarButtonPadding,
                                           .horizontalAlignment = ui::StackAlignment::Center,
                                           .verticalAlignment = ui::StackAlignment::Center,
                                           .onClicked = Move(clicked)});
    }

    if (ready) {
        ready = button.Value()->SetAccessibility(name, {}, ui::AccessibleBehavior::Custom,
                                                 ui::AccessibleBehavior::Auto, false);
    }

    if (ready) {
        ready = ui::SetTextToolTip(*button.Value(), allocator_, shaper_, toolTip);
    }

    if (!ready) {
        return Result<SharedPtr<ui::Button>>::Failure(ready.Error());
    }

    button.Value()->SetEnabled(false);
    return button;
}

Result<void> GraphTitleBar::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto back = MakeButton(
        ui::icons::ChevronLeft, Text(GraphBackText), Text(GraphBackToolTip),
        Delegate<void()>::CreateLambda([this]() noexcept { Step(GraphHistoryDirection::Back); }));
    auto forward =
        MakeButton(ui::icons::ChevronRight, Text(GraphForwardText), Text(GraphForwardToolTip),
                   Delegate<void()>::CreateLambda(
                       [this]() noexcept { Step(GraphHistoryDirection::Forward); }));
    if (!back || !forward) {
        return Result<void>::Failure(!back ? back.Error() : forward.Error());
    }

    auto frame = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto before =
        SharedPtr<ui::Separator>::TryMake(allocator_, allocator_, ui::Orientation::Vertical);
    auto line =
        SharedPtr<ui::Separator>::TryMake(allocator_, allocator_, ui::Orientation::Vertical);
    auto glyph = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto glyphPlace = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto trail = SharedPtr<ui::Breadcrumb>::TryMake(allocator_, allocator_, shaper_);
    auto menu = ui::MenuAnchor::MakeContextAnchor(allocator_);
    if (!frame || !row || !before || !line || !glyph || !glyphPlace || !trail || !menu) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    menu.Value()->SetMenuFactory(
        ui::MenuAnchor::MenuFactory::CreateRaw(this, &GraphTitleBar::MakeHistoryMenu));
    trail.Value()->SetPersistent(true);
    trail.Value()->SetOnCrumbClicked(
        Delegate<void(uint64)>::CreateRaw(this, &GraphTitleBar::OpenPlace));

    glyph.Value()->SetDesiredSize(TitleBarGlyphSize);
    auto ready = trail.Value()->Initialize(TitleBarFontSize);
    if (ready) {
        ready = glyph.Value()->SetStyleBrush(GlyphBrush(false));
    }

    if (ready) {
        // 여백만 두는 틀이다.
        ready = glyphPlace.Value()->SetStyleBrush(ui::StyleBrush::None());
    }

    if (ready) {
        ready = glyphPlace.Value()->SetPadding(TitleBarGlyphPadding);
    }

    if (ready) {
        ready = glyphPlace.Value()->TryAddChild(glyph.Value());
    }

    if (ready) {
        ready = row.Value()->TryAddSlot(before.Value(), {});
    }

    if (ready) {
        ready = row.Value()->TryAddSlot(back.Value(), {.alignment = ui::StackAlignment::Center});
    }

    if (ready) {
        ready = row.Value()->TryAddSlot(forward.Value(), {.alignment = ui::StackAlignment::Center});
    }

    if (ready) {
        ready = row.Value()->TryAddSlot(line.Value(), {});
    }

    if (ready) {
        ready =
            row.Value()->TryAddSlot(glyphPlace.Value(), {.alignment = ui::StackAlignment::Center});
    }

    if (ready) {
        ready = row.Value()->TryAddSlot(trail.Value(), {.rule = ui::StackSizeRule::Fill,
                                                        .alignment = ui::StackAlignment::Center});
    }

    if (ready) {
        ready = frame.Value()->SetStyleBrush(ui::StyleBrush::Color(ui::ThemeSlot::Header));
    }

    if (ready) {
        ready = frame.Value()->SetPadding(TitleBarPadding);
    }

    if (ready) {
        ready = frame.Value()->TryAddChild(row.Value());
    }

    if (ready) {
        ready = TryAddChild(frame.Value());
    }

    if (ready) {
        ready = TryAddChild(menu.Value());
    }

    if (!ready) {
        return ready;
    }

    frame_ = frame.Value();
    back_ = back.Value();
    forward_ = forward.Value();
    glyph_ = glyph.Value();
    trail_ = trail.Value();
    menu_ = menu.Value();
    initialized_ = true;
    return Result<void>::Success();
}

void GraphTitleBar::SetNavigator(GraphNavigator* navigator) noexcept {
    navigator_ = navigator;
    seen_ = 0;
    if (!initialized_ || navigator_ != nullptr) {
        return;
    }

    menu_->Close();
    trail_->ClearCrumbs();
    places_.Clear();
    back_->SetEnabled(false);
    forward_->SetEnabled(false);
}

void GraphTitleBar::SetDocumentName(const Text& name) noexcept {
    documentName_ = name.Clone();
    isTrailStale_ = true;
    seen_ = 0;
}

void GraphTitleBar::SetMainGraphName(const Text& name) noexcept {
    mainGraphName_ = name.Clone();
    isTrailStale_ = true;
    seen_ = 0;
}

void GraphTitleBar::ApplyTextContext(const ui::UiHostServices& host) noexcept {
    Element::ApplyTextContext(host);
    // 첫 조각은 풀어 둔 글이다.
    isTrailStale_ = true;
    seen_ = 0;
}

Result<void> GraphTitleBar::ReadDocumentName(String& out) const noexcept {
    return ResolveDisplayText(
        documentName_.IsEmpty() ? Text(GraphUnnamedDocumentText) : documentName_.Clone(), out);
}

Result<void> GraphTitleBar::RefreshTrail() noexcept {
    Array<GraphPlace> places(allocator_);
    if (auto collected = navigator_->CollectTrail(places); !collected) {
        return collected;
    }

    for (GraphPlace& place : places) {
        if (place.name.IsEmpty()) {
            if (auto named = ReadDocumentName(place.name); !named) {
                return named;
            }
        }
    }

    if (!isTrailStale_ && SamePlaces(places.View(), places_.View())) {
        return Result<void>::Success();
    }

    String mainGraph(allocator_);
    if (!mainGraphName_.IsEmpty()) {
        if (auto named = ResolveDisplayText(mainGraphName_.Clone(), mainGraph); !named) {
            return named;
        }
    }

    trail_->ClearCrumbs();
    places_ = Move(places);
    for (usize index = 0; index < places_.Size(); ++index) {
        auto pushed = trail_->PushCrumb(places_[index].name.View(), index);
        if (pushed && index == 0 && !mainGraph.IsEmpty()) {
            // 첫 자리는 주 그래프다. 조각이 둘이어도 가는 곳은 같다.
            pushed = trail_->PushCrumb(mainGraph.View(), index);
        }

        if (!pushed) {
            trail_->ClearCrumbs();
            places_.Clear();
            return pushed;
        }
    }

    isTrailStale_ = false;
    return glyph_->SetStyleBrush(GlyphBrush(places_.Size() > 1));
}

void GraphTitleBar::Update() noexcept {
    if (!initialized_ || navigator_ == nullptr || seen_ == navigator_->Revision()) {
        return;
    }

    // 실패해도 다음 변경까지 다시 하지 않는다(같은 까닭으로 프레임마다 실패한다).
    seen_ = navigator_->Revision();
    // NotReady는 캔버스가 사라진 그래프를 곧 떠난다는 뜻이다. 그때까지 앞의 경로를 둔다.
    if (auto refreshed = RefreshTrail(); !refreshed && refreshed.Error() != ErrorCode::NotReady) {
        Log::Warning(LogGraphView, "A graph title bar could not show its path ({Error})",
                     ErrorCodeName(refreshed.Error()));
    }

    back_->SetEnabled(navigator_->CanGoBack());
    forward_->SetEnabled(navigator_->CanGoForward());
}

void GraphTitleBar::FocusCanvas() const noexcept {
    const SharedPtr<GraphCanvas> canvas =
        navigator_ != nullptr ? navigator_->Canvas() : SharedPtr<GraphCanvas>();
    ui::Application* app = ui::Application::Find(*this);
    if (app == nullptr || !canvas) {
        return;
    }

    if (auto focused = app->SetFocus(TitleBarUser, *canvas); !focused) {
        Log::Info(LogGraphView,
                  "A graph canvas could not take the focus after navigation ({Error})",
                  ErrorCodeName(focused.Error()));
    }
}

void GraphTitleBar::Step(GraphHistoryDirection direction) noexcept {
    if (navigator_ == nullptr) {
        return;
    }

    if (direction == GraphHistoryDirection::Back ? navigator_->GoBack() : navigator_->GoForward()) {
        FocusCanvas();
    }
}

void GraphTitleBar::OpenPlace(uint64 index) noexcept {
    if (navigator_ == nullptr || index >= places_.Size()) {
        return;
    }

    const Guid graph = places_[static_cast<usize>(index)].graph;
    const bool isOpened = navigator_->OpenByInput(graph);
    // 새 탭으로 열었으면 초점은 그 탭의 것이다.
    const SharedPtr<GraphCanvas> canvas = navigator_->Canvas();
    if (isOpened && canvas && canvas->Graph() == graph) {
        FocusCanvas();
    }
}

void GraphTitleBar::GoToEntry(usize entry, Guid graph) noexcept {
    // 목록을 연 뒤에 지나온 길이 바뀌었으면 번호가 다른 자리다.
    if (navigator_ == nullptr || entry >= navigator_->History().Entries().Size() ||
        !(navigator_->History().Entries()[entry].graph == graph)) {
        return;
    }

    if (navigator_->GoTo(entry)) {
        FocusCanvas();
    }
}

ui::Button* GraphTitleBar::ButtonFor(GraphHistoryDirection direction) const noexcept {
    return direction == GraphHistoryDirection::Back ? back_.Get() : forward_.Get();
}

Result<void> GraphTitleBar::OpenHistoryMenu(GraphHistoryDirection direction, uint32 user,
                                            ui::FocusCause cause) noexcept {
    ui::AffineTransform2D inverse;
    if (!initialized_ || navigator_ == nullptr || !GetGeometry().render.TryInverse(inverse)) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 단추의 왼쪽 아래다(UE MenuPlacement_BelowAnchor).
    const ui::Geometry& button = ButtonFor(direction)->GetGeometry();
    menuDirection_ = direction;
    return menu_->OpenAt(inverse.Apply(button.render.Apply(Vec2{0.0f, button.size.y})), user,
                         cause);
}

Result<SharedPtr<ui::Element>> GraphTitleBar::MakeHistoryMenu() noexcept {
    if (navigator_ == nullptr) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
    }

    Array<GraphPlace> places(allocator_);
    if (auto collected = navigator_->CollectHistory(menuDirection_, places); !collected) {
        return Result<SharedPtr<ui::Element>>::Failure(collected.Error());
    }

    if (places.IsEmpty()) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotFound);
    }

    auto context = ui::MenuContext::ForElement(allocator_, *this, shaper_, *menu_);
    if (!context) {
        return Result<SharedPtr<ui::Element>>::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), menu_.Get());
    for (GraphPlace& place : places) {
        if (place.name.IsEmpty()) {
            if (auto named = ReadDocumentName(place.name); !named) {
                return Result<SharedPtr<ui::Element>>::Failure(named.Error());
            }
        }

        menu.AddEntry(Text::FromValue(place.name.View()),
                      {.execute = Delegate<void()>::CreateLambda(
                           [this, entry = place.entry, graph = place.graph]() noexcept {
                               GoToEntry(entry, graph);
                           })});
    }

    auto panel = menu.MakePanel();
    if (!panel) {
        return Result<SharedPtr<ui::Element>>::Failure(panel.Error());
    }

    return Result<SharedPtr<ui::Element>>::Success(panel.Value());
}

ui::Button* GraphTitleBar::BackButton() const noexcept {
    return back_.Get();
}

ui::Button* GraphTitleBar::ForwardButton() const noexcept {
    return forward_.Get();
}

ui::Breadcrumb* GraphTitleBar::Trail() const noexcept {
    return trail_.Get();
}

ui::MenuPanel* GraphTitleBar::OpenedHistoryMenu() const noexcept {
    return menu_ && menu_->IsOpen() ? ui::ElementCast<ui::MenuPanel>(menu_->MenuContent())
                                    : nullptr;
}

Vec2 GraphTitleBar::ComputeDesiredSize(float) const noexcept {
    return frame_ ? frame_->GetDesiredSize() : Vec2{};
}

Result<void> GraphTitleBar::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!initialized_) {
        return Result<void>::Success();
    }

    if (auto placed =
            frame_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}));
        !placed) {
        return placed;
    }

    // 메뉴 자리는 원점에 크기 0이다(지점은 OpenAt이 준다).
    return menu_->ArrangeIfNeeded(geometry.MakeChild({}, {1, 0, 0, 1, 0, 0}, {}, {}));
}

ui::PointerReply GraphTitleBar::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    // 단추는 오른쪽 버튼을 받지 않아 여기로 올라온다.
    if (initialized_ && event.type == ui::PointerEventType::Up &&
        event.button == input::MouseButton::Right) {
        for (const GraphHistoryDirection direction :
             {GraphHistoryDirection::Back, GraphHistoryDirection::Forward}) {
            const ui::Button* button = ButtonFor(direction);
            if (button->IsEnabled() && button->GetGeometry().Contains(event.position)) {
                if (auto opened = OpenHistoryMenu(direction, event.userId); !opened) {
                    Log::Warning(LogGraphView, "A graph history menu could not open ({Error})",
                                 ErrorCodeName(opened.Error()));
                }

                return {.handled = true};
            }
        }
    }

    return Element::OnPointerEvent(event);
}

ui::KeyReply GraphTitleBar::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    const ui::Application* app = ui::Application::Find(*this);
    if (initialized_ && app != nullptr && key.input.type == input::InputEventType::KeyDown &&
        key.input.key == input::Key::F10 && key.chord.shift && !key.chord.control &&
        !key.chord.alt) {
        const SharedPtr<ui::Element> focus = app->GetFocus(key.user);
        for (const GraphHistoryDirection direction :
             {GraphHistoryDirection::Back, GraphHistoryDirection::Forward}) {
            if (focus.Get() == ButtonFor(direction) &&
                OpenHistoryMenu(direction, key.user, ui::FocusCause::Navigation)) {
                return ui::KeyReply::Handled();
            }
        }
    }

    return Element::OnKeyEvent(key);
}

} // namespace rocks::editor
