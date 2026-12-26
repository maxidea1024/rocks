#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorPreviewViewportTool.h>

#include "EditorViewportLog.h"
#include "ViewportTextBox.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Menus/ShellMenuToolBar.h>
#include <EditorFramework/Rendering/SceneViewRegistry.h>
#include <EditorFramework/Rendering/ShellSceneRendering.h>
#include <EditorViewport/EditorPreviewScene.h>
#include <EditorViewport/EditorViewportCommandIds.h>
#include <EditorViewport/EditorViewportCommands.h>
#include <EditorViewport/EditorViewportGizmoModes.h>
#include <EditorViewport/EditorViewportGrid.h>
#include <EditorViewport/EditorViewportView.h>
#include <EditorViewport/EditorViewportViewCommands.h>
#include <Localization/Loc.h>
#include <PlatformWindow/RemoteSession.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

// 에셋 미리보기 viewport다(Docs/Design/RocksStrata 48.4절 4).
namespace rocks::editor {

namespace {

constexpr TextLiteral PreviewUnavailableHint =
    Loc("AssetEditor.Preview.Unavailable", "The preview is not available");
constexpr TextLiteral PreviewPreparingHint =
    Loc("AssetEditor.Preview.Preparing", "Preparing preview...");

// 알림 글 상자의 가장 작은 높이와 viewport 가장자리까지의 여백이다.
constexpr Vec2 PreviewNoticeMinimum{0.0f, 24.0f};
constexpr float PreviewNoticeMargin = 8.0f;

// Show 메뉴에서 Grid 뒤에 서는 미리보기 토글이다.
constexpr Guid PreviewShowCommands[] = {EditorViewportToggleFloorCommand,
                                        EditorViewportToggleEnvironmentCommand};

// 자식 자리의 평행 이동이다.
constexpr ui::AffineTransform2D PreviewOffset(float x, float y) noexcept {
    return {1, 0, 0, 1, x, y};
}

} // namespace

EditorPreviewViewport::EditorPreviewViewport(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                                             const EditorPreviewViewportArgs& args) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), args_(args),
      toolbarContext_{this} {
    views_ = args_.views != nullptr ? args_.views
                                    : (args_.scenes != nullptr ? &args_.scenes->Views() : nullptr);
}

EditorPreviewViewport::~EditorPreviewViewport() noexcept {
    // view 토큰 → 툴바 → 요소(렌더 타깃) 순서로 놓는다(37.12절 5와 같다).
    registration_.Reset();
    toolBar_.Reset();
    if (contextMenu_) {
        contextMenu_->DisconnectMenu();
    }

    if (view_) {
        // 요소는 트리가 더 쥘 수 있다 — 이 객체를 가리키는 것을 먼저 푼다.
        view_->SetInteraction(nullptr);
        view_->SetOnViewChanged({});
    }
}

Result<void> EditorPreviewViewport::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto view = SharedPtr<EditorViewportView>::TryMake(allocator_, allocator_, args_.scenes,
                                                       EditorViewportType::Perspective);
    auto host = SharedPtr<ui::Overlay>::TryMake(allocator_, allocator_);
    auto menu = ui::MenuAnchor::MakeContextAnchor(allocator_);
    if (!view || !host || !menu) {
        return Result<void>::Failure(!menu ? menu.Error() : ErrorCode::OutOfMemory);
    }

    auto hint =
        ui::MakePlainLabel(allocator_, shaper_, Text(PreviewUnavailableHint), ui::NormalFontSize);
    if (!hint) {
        return Result<void>::Failure(hint.Error());
    }

    auto notice = MakeViewportTextBox(allocator_, shaper_, PreviewNoticeMinimum);
    if (!notice) {
        return Result<void>::Failure(notice.Error());
    }

    noticeBox_ = Move(notice.Value().box);
    noticeLabel_ = Move(notice.Value().label);
    view_ = Move(view.Value());
    toolBarHost_ = Move(host.Value());
    hint_ = Move(hint.Value());
    contextMenu_ = Move(menu.Value());
    hint_->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
    hint_->SetVisibility(ui::Visibility::Collapsed);

    // 원격 접속이면 끈다(STD308 — 레벨 viewport와 같은 규칙).
    view_->SetRealtime(!platform::IsRemoteSession());
    view_->SetGridVisible(false);
    EditorViewportCamera camera = view_->Navigation().Camera();
    camera.perspective.rotation = Rotator<double>(args_.initialPitch, args_.initialYaw, 0.0);
    Result<void> built = view_->Navigation().SetCamera(camera);
    EditorPreviewViewport* self = this;
    view_->SetInteraction(this);
    view_->SetOnViewChanged(EditorViewportView::ViewChangedHandler::CreateLambda([self]() noexcept {
        // 콤보 글(보기 종류·보기 모드)이 따라간다.
        self->RefreshToolBar();
    }));
    if (built) {
        built = BuildCommands();
    }

    toolbarTarget_ = {.view = view_.Get(),
                      .commands = commands_.Get(),
                      .shaper = shaper_,
                      .showCommands = Span<const Guid>(PreviewShowCommands),
                      .showMenu = &showMenu_};
    if (built) {
        built = TryAddChild(view_);
    }

    if (built) {
        built = TryAddChild(hint_);
    }

    if (built) {
        built = TryAddChild(noticeBox_);
    }

    if (built) {
        built = TryAddChild(toolBarHost_);
    }

    if (built) {
        built = TryAddChild(contextMenu_);
    }

    if (!built) {
        return built;
    }

    initialized_ = true;
    UpdateHint();
    return Result<void>::Success();
}

void EditorPreviewViewport::SetScene(EditorPreviewScene* scene) noexcept {
    if (scene_ == scene) {
        return;
    }

    drag_ = RigDrag::None;
    pickState_ = PickState::None;
    registration_.Reset();
    scene_ = scene;
    if (view_) {
        // 앞 장면의 그림을 남기지 않는다.
        view_->DropSceneImage();
    }

    if (scene_ != nullptr && views_ != nullptr) {
        auto added = views_->Add(scene_->GetWorld(), *this);
        if (added) {
            registration_ = Move(added.Value());
        } else {
            Log::Error(LogEditorViewport,
                       "The preview viewport could not join the scene views ({Error}); it shows no "
                       "scene",
                       ErrorCodeName(added.Error()));
        }
    }

    framePending_ = scene_ != nullptr;
    UpdateHint();
}

void EditorPreviewViewport::SetTargetBounds(TargetBounds&& bounds) noexcept {
    targetBounds_ = Move(bounds);
}

void EditorPreviewViewport::SetStageBounds(TargetBounds&& bounds) noexcept {
    stageBounds_ = Move(bounds);
}

void EditorPreviewViewport::SetOnFocus(FocusHandler&& handler) noexcept {
    onFocus_ = Move(handler);
}

void EditorPreviewViewport::RequestFrame() noexcept {
    if (scene_ == nullptr) {
        return;
    }

    framePending_ = true;
    if (view_) {
        // Realtime이 꺼져도 다음 장면 프레임이 온다.
        view_->RequestRedraw();
    }
}

void EditorPreviewViewport::SetProblem(Text&& problem) noexcept {
    problem_ = Move(problem);
    // 글이 바뀌었을 수 있다 — 다시 묶는다.
    hintShown_ = EditorPreviewHint::None;
    UpdateHint();
}

Result<void> EditorPreviewViewport::SetOverlay(const SharedPtr<ui::Element>& overlay) noexcept {
    if (!initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (overlay_) {
        (void)RemoveChild(*overlay_);
        overlay_.Reset();
    }

    if (!overlay) {
        return Result<void>::Success();
    }

    // 그림(첫 자식) 바로 위다.
    auto added = TryInsertChild(1, overlay);
    if (added) {
        overlay_ = overlay;
    }

    return added;
}

void EditorPreviewViewport::SetShowMenu(ui::MenuFill&& fill) noexcept {
    showMenu_ = Move(fill);
}

void EditorPreviewViewport::SetPreparing(bool preparing) noexcept {
    if (isPreparing_ != preparing) {
        isPreparing_ = preparing;
        UpdateHint();
    }
}

void EditorPreviewViewport::SetNotice(Text&& notice) noexcept {
    hasNotice_ = !notice.IsEmpty();
    if (!noticeLabel_) {
        return;
    }

    if (hasNotice_) {
        if (auto bound =
                ui::BindPlainLabel(*noticeLabel_, shaper_, Move(notice), ui::NormalFontSize);
            !bound) {
            hasNotice_ = false;
            Log::Warning(LogEditorViewport, "The preview notice could not be shown ({Error})",
                         ErrorCodeName(bound.Error()));
        }
    }

    UpdateNoticeVisibility();
}

bool EditorPreviewViewport::IsNoticeShown() const noexcept {
    return noticeBox_ && noticeBox_->GetVisibility() != ui::Visibility::Collapsed;
}

void EditorPreviewViewport::UpdateNoticeVisibility() noexcept {
    noticeBox_->SetVisibility(hasNotice_ && hintShown_ == EditorPreviewHint::None
                                  ? ui::Visibility::HitTestInvisible
                                  : ui::Visibility::Collapsed);
}

const ui::CommandList* EditorPreviewViewport::Commands() const noexcept {
    return commands_.Get();
}

void EditorPreviewViewport::RefreshToolBar() noexcept {
    if (toolBar_) {
        toolBar_->RequestRebuild();
    }
}

Result<void> EditorPreviewViewport::BuildCommands() noexcept {
    const ui::CommandSet* set =
        args_.commands != nullptr ? args_.commands->FindSet(EditorViewportCommandSetName) : nullptr;
    if (set == nullptr) {
        Log::Warning(LogEditorViewport,
                     "The preview viewport has no {Set} command set; its shortcuts and tool bar "
                     "commands are unavailable",
                     EditorViewportCommandSetName);
        return Result<void>::Success();
    }

    auto list = SharedPtr<ui::CommandList>::TryMake(allocator_, allocator_, *set,
                                                    args_.commands->Bindings());
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    EditorPreviewViewport* self = this;
    Result<void> mapped = MapEditorViewportViewCommands(*list.Value(), *view_);
    if (mapped) {
        mapped =
            list.Value()->Map(EditorViewportFrameSelectedCommand,
                              {.execute = Delegate<void()>::CreateLambda([self]() noexcept {
                                   if (!self->onFocus_.IsBound() || !self->onFocus_.Execute()) {
                                       self->RequestFrame();
                                   }
                               }),
                               .canExecute = Delegate<bool()>::CreateLambda(
                                   [self]() noexcept { return self->scene_ != nullptr; })});
    }

    if (mapped) {
        mapped =
            list.Value()->Map(EditorViewportToggleFloorCommand,
                              {.execute = Delegate<void()>::CreateLambda([self]() noexcept {
                                   self->scene_->SetFloorVisible(!self->scene_->IsFloorVisible());
                                   self->view_->RequestRedraw();
                               }),
                               .canExecute = Delegate<bool()>::CreateLambda(
                                   [self]() noexcept { return self->scene_ != nullptr; }),
                               .isChecked = Delegate<bool()>::CreateLambda([self]() noexcept {
                                   return self->scene_ != nullptr && self->scene_->IsFloorVisible();
                               })});
    }

    if (mapped) {
        mapped = list.Value()->Map(
            EditorViewportToggleEnvironmentCommand,
            {.execute = Delegate<void()>::CreateLambda([self]() noexcept {
                 self->scene_->SetEnvironmentVisible(!self->scene_->IsEnvironmentVisible());
                 self->view_->RequestRedraw();
             }),
             .canExecute = Delegate<bool()>::CreateLambda(
                 [self]() noexcept { return self->scene_ != nullptr; }),
             .isChecked = Delegate<bool()>::CreateLambda([self]() noexcept {
                 return self->scene_ != nullptr && self->scene_->IsEnvironmentVisible();
             })});
    }

    // 도구의 gizmo다(MeshEditor 16.7절 6 — UE FEditorViewportClient의 widget 모드 명령).
    const auto modes = [self]() noexcept {
        return self->tool_ != nullptr ? self->tool_->GizmoModes() : nullptr;
    };
    for (const EditorViewportGizmoModeCommand& command : EditorViewportGizmoModeCommands) {
        const EditorViewportGizmoMode mode = command.mode;
        if (mapped) {
            mapped = list.Value()->Map(
                command.id, {.execute = Delegate<void()>::CreateLambda(
                                 [modes, mode]() noexcept { modes()->SetMode(mode); }),
                             .canExecute = Delegate<bool()>::CreateLambda([modes, mode]() noexcept {
                                 const EditorViewportGizmoModes* const now = modes();
                                 return now != nullptr && now->CanSetMode(mode);
                             }),
                             .isChecked = Delegate<bool()>::CreateLambda([modes, mode]() noexcept {
                                 const EditorViewportGizmoModes* const now = modes();
                                 return now != nullptr && now->IsModeActive(mode);
                             })});
        }
    }

    if (mapped) {
        mapped =
            list.Value()->Map(EditorViewportCycleGizmoModeCommand,
                              {.execute = Delegate<void()>::CreateLambda(
                                   [modes]() noexcept { modes()->CycleMode(); }),
                               .canExecute = Delegate<bool()>::CreateLambda([modes]() noexcept {
                                   const EditorViewportGizmoModes* const now = modes();
                                   return now != nullptr && now->CanCycleMode();
                               })});
    }

    if (!mapped) {
        return mapped;
    }

    commands_ = Move(list.Value());
    return Result<void>::Success();
}

void EditorPreviewViewport::BuildToolBar() noexcept {
    ui::Application* app = ui::Application::Find(*this);
    if (app == nullptr) {
        // 아직 창에 붙지 않았다 — 다음 배치가 다시 한다.
        return;
    }

    toolBarTried_ = true;
    if (args_.menus == nullptr) {
        return;
    }

    auto toolBar =
        UniquePtr<ShellMenuToolBar>::TryMake(allocator_, allocator_, *args_.menus, shaper_, true);
    Result<void> built = toolBar ? toolBar.Value()->AddMenuContext(toolbarContext_)
                                 : Result<void>::Failure(toolBar.Error());
    if (built && commands_) {
        built = toolBar.Value()->AddCommands(*commands_);
    }

    if (built) {
        built = toolBar.Value()->Build(*app, EditorPreviewToolbarMenuName, toolBarHost_);
    }

    if (!built) {
        Log::Warning(LogEditorViewport, "The preview tool bar could not be built ({Error})",
                     ErrorCodeName(built.Error()));
        return;
    }

    toolBar_ = Move(toolBar.Value());
    // 새 툴바 크기는 다음 배치가 잰다.
    InvalidateLayout();
}

Vec2 EditorPreviewViewport::ComputeDesiredSize(float) const noexcept {
    // 독 칸이 크기를 정한다(viewport는 바라는 크기가 없다).
    return toolBarHost_ ? Vec2{0.0f, toolBarHost_->GetDesiredSize().y} : Vec2{};
}

Result<void> EditorPreviewViewport::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!initialized_) {
        return Result<void>::Success();
    }

    // 탭이 다른 창으로 옮겨 가면 그 창에서 툴바를 다시 짓는다.
    if (toolBar_) {
        const ui::Application* app = ui::Application::Find(*this);
        if (app != nullptr && !toolBar_->IsBuiltFor(*app)) {
            toolBar_.Reset();
            toolBarTried_ = false;
        }
    }

    if (!toolBarTried_) {
        BuildToolBar();
        // 새 툴바는 이번 측정이 끝난 뒤 붙었다 — 배치 전에 자식 배율로 잰다.
        if (auto measured = toolBarHost_->Prepass(MeasuredLayoutScale() * RelativeLayoutScale());
            !measured) {
            return measured;
        }
    }

    UpdateHint();
    const float width = geometry.size.x;
    const float desired = toolBarHost_->GetDesiredSize().y;
    const float bar = desired < geometry.size.y ? desired : geometry.size.y;
    const float below = geometry.size.y - bar;
    Result<void> arranged = toolBarHost_->ArrangeIfNeeded(
        geometry.MakeChild({width, bar}, PreviewOffset(0, 0), {}, {}));
    if (arranged) {
        arranged = view_->ArrangeIfNeeded(
            geometry.MakeChild({width, below}, PreviewOffset(0, bar), {}, {}));
    }

    if (arranged && overlay_) {
        arranged = overlay_->ArrangeIfNeeded(
            geometry.MakeChild({width, below}, PreviewOffset(0, bar), {}, {}));
    }

    if (arranged) {
        arranged =
            contextMenu_->ArrangeIfNeeded(geometry.MakeChild({}, PreviewOffset(0, bar), {}, {}));
    }

    if (arranged && hint_->GetVisibility() != ui::Visibility::Collapsed) {
        const Vec2 size = hint_->GetDesiredSize();
        arranged = hint_->ArrangeIfNeeded(geometry.MakeChild(
            size, PreviewOffset((width - size.x) * 0.5f, bar + (below - size.y) * 0.5f), {}, {}));
    }

    if (arranged && IsNoticeShown()) {
        const Vec2 desiredNotice = noticeBox_->GetDesiredSize();
        const float available = math::Max(width - PreviewNoticeMargin * 2.0f, 0.0f);
        const Vec2 size{math::Min(desiredNotice.x, available), desiredNotice.y};
        arranged = noticeBox_->ArrangeIfNeeded(geometry.MakeChild(
            size,
            PreviewOffset(PreviewNoticeMargin,
                          math::Max(geometry.size.y - PreviewNoticeMargin - size.y, bar)),
            {}, {}));
    }

    return arranged;
}

EditorPreviewHint EditorPreviewViewport::CurrentHint() const noexcept {
    if (!problem_.IsEmpty()) {
        return EditorPreviewHint::Problem;
    }

    if (scene_ == nullptr || !registration_.IsActive()) {
        return EditorPreviewHint::Unavailable;
    }

    return isPreparing_ || (framePending_ && !view_->HasSceneImage()) ? EditorPreviewHint::Preparing
                                                                      : EditorPreviewHint::None;
}

void EditorPreviewViewport::UpdateHint() noexcept {
    if (!hint_) {
        return;
    }

    const EditorPreviewHint shown = CurrentHint();
    if (shown == hintShown_ && shown != EditorPreviewHint::None) {
        return;
    }

    if (shown != EditorPreviewHint::None) {
        Result<void> bound = shown == EditorPreviewHint::Problem
                                 ? ui::BindPlainLabel(*hint_, shaper_, problem_, ui::NormalFontSize)
                                 : ui::BindPlainLabel(*hint_, shaper_,
                                                      Text(shown == EditorPreviewHint::Preparing
                                                               ? PreviewPreparingHint
                                                               : PreviewUnavailableHint),
                                                      ui::NormalFontSize);
        if (!bound) {
            Log::Warning(LogEditorViewport, "The preview hint could not be shown ({Error})",
                         ErrorCodeName(bound.Error()));
        }
    }

    hintShown_ = shown;
    // 안내 글은 맞음 대상이 아니다(누름은 viewport가 받는다).
    hint_->SetVisibility(shown != EditorPreviewHint::None ? ui::Visibility::HitTestInvisible
                                                          : ui::Visibility::Collapsed);
    UpdateNoticeVisibility();
}

bool EditorPreviewViewport::TryFrame() noexcept {
    // 첫 배치 전에는 화면비를 모른다(맞추기 거리가 화면비에 달렸다).
    if (view_->PixelSize().x <= 0 || view_->PixelSize().y <= 0) {
        return false;
    }

    const Optional<Box<double>> bounds =
        targetBounds_.IsBound() ? targetBounds_.Execute() : Optional<Box<double>>();
    if (!bounds.HasValue()) {
        return false;
    }

    const Box<double>& box = bounds.Value();
    const Optional<Box<double>> stage =
        stageBounds_.IsBound() ? stageBounds_.Execute() : Optional<Box<double>>();
    Result<void> framed = scene_->FitToTarget(stage.HasValue() ? stage.Value() : box);
    if (framed) {
        framed = view_->FrameBox(box.Center(), box.HalfExtents());
    }

    if (!framed) {
        Log::Warning(LogEditorViewport, "The preview could not frame its target ({Error})",
                     ErrorCodeName(framed.Error()));
    }

    // 잘못된 경계로 프레임마다 다시 시도하지 않는다.
    framePending_ = false;
    return true;
}

bool EditorPreviewViewport::IsOnScreen() const noexcept {
    return ui::Application::Find(*this) != nullptr;
}

bool EditorPreviewViewport::FillSceneView(render::ViewDesc& view, render::ViewId id) noexcept {
    // 가린 탭은 그리지 않는다(STD308).
    if (scene_ == nullptr || !IsOnScreen()) {
        return false;
    }

    if (framePending_) {
        const bool isFramed = TryFrame();
        UpdateHint();
        if (!isFramed && !view_->HasSceneImage()) {
            // 대상이 오기 전의 빈 바닥은 보이지 않는다(안내 글이 보인다).
            return false;
        }
    }

    // 편집 view라야 격자(DrawSceneViewElements)를 받는다. 광원 아이콘은 편집 World에만 생기므로
    // 미리보기에는 보이지 않는다.
    return view_->FillView(view, id, true);
}

void EditorPreviewViewport::OnSceneViewDrawn() noexcept {
    if (pickState_ == PickState::Loaded) {
        pickState_ = PickState::Sent;
    }

    view_->NotifySceneFrame();
    if (IsPickPending()) {
        // 답은 뒤 프레임이 거둔다. Realtime이 꺼져 있어도 올 때까지 그린다.
        view_->RequestRedraw();
    }

    UpdateHint();
}

void EditorPreviewViewport::OnSceneChanged() noexcept {
    view_->RequestRedraw();
}

Result<void> EditorPreviewViewport::DrawSceneViewElements(const render::ViewDesc& view,
                                                          SceneViewElements& out) noexcept {
    lastGridLines_ = 0;
    if (view_->IsGridVisible()) {
        const auto lineCount = [&out]() noexcept {
            return out.Lines(render::RenderDepthGroup::World).Size() +
                   out.Lines(render::RenderDepthGroup::Foreground).Size();
        };
        const usize before = lineCount();
        if (auto added =
                AppendEditorViewportGrid(view_->Navigation().Camera(), view_->PixelSize(), out);
            !added) {
            return added;
        }

        lastGridLines_ = lineCount() - before;
    }

    return tool_ != nullptr ? tool_->DrawElements(view, out) : Result<void>::Success();
}

void EditorPreviewViewport::SetTool(EditorPreviewViewportTool* tool) noexcept {
    if (tool_ == tool) {
        return;
    }

    if (toolPress_) {
        toolPress_ = false;
        tool_->OnPressLost();
    }

    tool_ = tool;
    if (view_) {
        view_->RequestRedraw();
    }
}

ui::KeyReply EditorPreviewViewport::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    const bool down = key.input.type == input::InputEventType::KeyDown;
    const bool up = key.input.type == input::InputEventType::KeyUp;
    const bool plain = !key.chord.control && !key.chord.alt && !key.chord.shift;
    // K·L은 왼쪽 끌기의 뜻을 바꾼다(UE Sky·Light Rotation interaction). 뗌은 수정키와 무관하게
    // 받는다.
    if (key.input.key == input::Key::K && (up || (down && plain))) {
        skyKeyDown_ = down;
        return ui::KeyReply::Handled();
    }

    if (key.input.key == input::Key::L && (up || (down && plain))) {
        lightKeyDown_ = down;
        return ui::KeyReply::Handled();
    }

    if (tool_ != nullptr && (down || up) && tool_->OnKeyEvent(key)) {
        return ui::KeyReply::Handled();
    }

    if (down && commands_ && commands_->Process(key.chord, key.input.repeat)) {
        return ui::KeyReply::Handled();
    }

    return Element::OnKeyEvent(key);
}

void EditorPreviewViewport::OnViewFocusLost() noexcept {
    // 뗌이 오지 않는다. 눌린 채로 두면 돌아온 뒤의 왼쪽 끌기가 카메라 대신 하늘·빛을 돌린다.
    skyKeyDown_ = false;
    lightKeyDown_ = false;
    if (tool_ != nullptr) {
        tool_->OnViewFocusLost();
    }
}

bool EditorPreviewViewport::OnKey(const EditorViewportKey& key) noexcept {
    return tool_ != nullptr && tool_->OnKey(key);
}

bool EditorPreviewViewport::OnPress(const EditorViewportPointer& pointer) noexcept {
    if (pointer.button != EditorViewportButton::Left || scene_ == nullptr) {
        return false;
    }

    if (!skyKeyDown_ && !lightKeyDown_) {
        if (tool_ == nullptr) {
            return false;
        }

        // 받는 동안 초점을 옮기면 그 자리에서 OnPressLost가 와 toolPress_를 끈다. 그래서 부르기
        // 전에 켠다.
        toolPress_ = true;
        const bool taken = tool_->OnPress(pointer);
        toolPress_ = toolPress_ && taken;
        return taken;
    }

    drag_ = skyKeyDown_ ? RigDrag::Sky : RigDrag::Light;
    dragPixel_ = pointer.pixel;
    return true;
}

void EditorPreviewViewport::OnDrag(const EditorViewportPointer& pointer) noexcept {
    if (toolPress_) {
        tool_->OnDrag(pointer);
        return;
    }
    if (scene_ == nullptr || drag_ == RigDrag::None) {
        return;
    }

    const double right = (pointer.pixel.x - dragPixel_.x) * RigDegreesPerPixel;
    // 화면 아래로 끌면 양수다(UE MouseDeltaY는 위가 양수라 부호가 반대다).
    const double downward = (pointer.pixel.y - dragPixel_.y) * RigDegreesPerPixel;
    dragPixel_ = pointer.pixel;
    const Result<void> turned = drag_ == RigDrag::Sky
                                    ? scene_->SetSkyRotation(scene_->SkyRotation() - right)
                                    : scene_->SetLightDirection(scene_->LightPitch() + downward,
                                                                scene_->LightYaw() - right);
    if (!turned) {
        Log::Warning(LogEditorViewport, "The preview lighting could not be turned ({Error})",
                     ErrorCodeName(turned.Error()));
    }

    view_->RequestRedraw();
}

void EditorPreviewViewport::OnRelease(const EditorViewportPointer& pointer) noexcept {
    drag_ = RigDrag::None;
    if (toolPress_) {
        toolPress_ = false;
        tool_->OnRelease(pointer);
    }
}

void EditorPreviewViewport::OnPressLost() noexcept {
    drag_ = RigDrag::None;
    if (toolPress_) {
        toolPress_ = false;
        tool_->OnPressLost();
    }
}

void EditorPreviewViewport::OnOtherButtonDown(EditorViewportButton button) noexcept {
    if (toolPress_) {
        tool_->OnOtherButtonDown(button);
    }
}

void EditorPreviewViewport::OnHover(const Optional<EditorViewportPointer>& pointer) noexcept {
    if (tool_ != nullptr) {
        tool_->OnHover(pointer);
    }
}

Optional<input::MouseCursor>
EditorPreviewViewport::Cursor(const EditorViewportPointer& pointer) const noexcept {
    return tool_ != nullptr ? tool_->Cursor(pointer) : Optional<input::MouseCursor>();
}

void EditorPreviewViewport::OnClick(const EditorViewportClick& click) noexcept {
    if (tool_ != nullptr) {
        tool_->OnClick(click);
    }

    RequestPick(click);
}

void EditorPreviewViewport::OnMarquee(const EditorViewportMarquee& marquee) noexcept {
    if (tool_ != nullptr) {
        tool_->OnMarquee(marquee);
    }
}

} // namespace rocks::editor
