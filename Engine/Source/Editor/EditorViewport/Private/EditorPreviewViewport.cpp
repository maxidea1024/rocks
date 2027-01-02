#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorPreviewViewportTool.h>

#include "EditorViewportLog.h"
#include "PreviewAlertStrip.h"
#include "PreviewLightArrow.h"
#include "PreviewPostProcess.h"
#include "ViewportTextBox.h"

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector4.h>
#include <Platform/Clock.h>
#include <Platform/File.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Menus/ShellMenuToolBar.h>
#include <EditorFramework/Rendering/SceneViewRegistry.h>
#include <EditorFramework/Rendering/ShellSceneRendering.h>
#include <EditorViewport/AssetPreviewSettings.h>
#include <EditorViewport/EditorPreviewScene.h>
#include <EditorViewport/EditorViewportCommandIds.h>
#include <EditorViewport/EditorViewportCommands.h>
#include <EditorViewport/EditorViewportGizmoModes.h>
#include <EditorViewport/EditorViewportGrid.h>
#include <EditorViewport/EditorViewportModuleApi.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <EditorViewport/EditorViewportSnapCommands.h>
#include <EditorViewport/EditorViewportView.h>
#include <EditorViewport/EditorViewportViewCommands.h>
#include <EditorViewport/EditorViewportWorldView.h>
#include <Localization/Loc.h>
#include <PlatformWindow/RemoteSession.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiCore/Styles/ToolBarStyle.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <World/Lights/DirectionalLightComponent.generated.h>
#include <World/Lights/DirectionalLightComponent.h>
#include <World/World.h>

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
// 글 한 줄이면 상자가 가장 작은 높이가 되고, 여러 줄이면 위아래에 이만큼 남는다.
constexpr Vec4 PreviewNoticePadding{8.0f, 4.0f, 8.0f, 4.0f};
// 위쪽 띠다(UE FMaterialEditor::DrawMessages의 높이).
constexpr float PreviewBannerHeight = 25.0f;
constexpr Vec4 PreviewBannerPadding{8.0f, 0.0f, 8.0f, 0.0f};

// 프로필을 넘길 수 있는 가장 작은 프로필 수다.
constexpr usize MinimumProfilesToStep = 2;

// 자식 자리의 평행 이동이다.
// 끼운 화면은 3D 화면 바로 위, 안내 글 아래에 선다.
constexpr usize ReplacementChildIndex = 1;

constexpr ui::AffineTransform2D PreviewOffset(float x, float y) noexcept {
    return {1, 0, 0, 1, x, y};
}

} // namespace

EditorPreviewViewport::EditorPreviewViewport(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                                             const EditorPreviewViewportArgs& args) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), args_(args),
      snapping_(allocator), toolbarContext_{this} {
    views_ = args_.views != nullptr ? args_.views
                                    : (args_.scenes != nullptr ? &args_.scenes->Views() : nullptr);
}

EditorPreviewViewport::~EditorPreviewViewport() noexcept {
    if (synced_.IsValid()) {
        (void)args_.settings->OnSynced().Remove(synced_);
    }

    // view 토큰 → 툴바 → 요소(렌더 타깃) 순서로 놓는다(37.12절 5와 같다).
    registration_.Reset();
    if (scene_ != nullptr) {
        ForgetEditorViewportView(scene_->GetWorld());
    }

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

    if (auto made = BuildCornerBox(hint_, text::TextAlignment::Center); !made) {
        return made;
    }

    if (auto made = BuildCornerBox(notice_, text::TextAlignment::Left); !made) {
        return made;
    }

    if (auto made = BuildCornerBox(cornerText_, text::TextAlignment::Left); !made) {
        return made;
    }

    if (auto made = BuildBanner(); !made) {
        return made;
    }

    if (auto made = BuildAlert(); !made) {
        return made;
    }

    view_ = Move(view.Value());
    toolBarHost_ = Move(host.Value());
    contextMenu_ = Move(menu.Value());

    // 원격 접속이면 끈다(STD308 — 레벨 viewport와 같은 규칙).
    view_->SetRealtime(!platform::IsRemoteSession());
    view_->SetGridVisible(false);
    EditorViewportCamera camera = view_->Navigation().Camera();
    camera.perspective.rotation = Rotator<double>(args_.initialPitch, args_.initialYaw, 0.0);
    camera.nearPlane = args_.nearPlane;
    Result<void> built = view_->Navigation().SetCamera(camera);
    EditorPreviewViewport* self = this;
    view_->SetInteraction(this);
    view_->SetOnViewChanged(EditorViewportView::ViewChangedHandler::CreateLambda([self]() noexcept {
        // 콤보 글(보기 종류·보기 모드)이 따라간다.
        self->RefreshToolBar();
    }));
    if (args_.settings != nullptr) {
        // 붙지 못하면 로그에 남고 자기 값을 쓴다.
        (void)snapping_.Attach(*args_.settings, platform::PhysicalFileSystem());
        shownGizmoScale_ = snapping_.GizmoScale();
        auto synced = args_.settings->OnSynced().TryAddLambda(
            [self](const config::SyncChanges&) noexcept { self->OnSettingsSynced(); });
        if (!synced) {
            return Result<void>::Failure(synced.Error());
        }

        synced_ = synced.Value();
    }

    if (built) {
        built = BuildCommands();
    }

    toolbarTarget_ = {.view = view_.Get(),
                      .commands = commands_.Get(),
                      .shaper = shaper_,
                      .showMenu = &showMenu_,
                      .snapping = args_.settings != nullptr ? &snapping_ : nullptr};
    if (built) {
        built = TryAddChild(view_);
    }

    if (built) {
        built = TryAddChild(hint_.box);
    }

    if (built) {
        built = TryAddChild(notice_.box);
    }

    if (built) {
        built = TryAddChild(cornerText_.box);
    }

    if (built) {
        built = TryAddChild(toolBarHost_);
    }

    if (built) {
        built = TryAddChild(banner_);
    }

    if (built) {
        built = TryAddChild(alert_->Root());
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

    EndRigDrag();
    pickState_ = PickState::None;
    registration_.Reset();
    if (scene_ != nullptr) {
        ForgetEditorViewportView(scene_->GetWorld());
    }

    scene_ = scene;
    if (view_) {
        // 앞 장면의 그림을 남기지 않는다.
        view_->DropSceneImage();
        view_->SetKeepsDrawing(false);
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

void EditorPreviewViewport::SetAssetDrop(EditorPreviewAssetDrop&& drop) noexcept {
    assetDrop_ = Move(drop);
    dropHint_.Reset(*this);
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
    SetCorner(notice_, Move(notice));
}

void EditorPreviewViewport::SetCornerText(Text&& text) noexcept {
    SetCorner(cornerText_, Move(text));
}

Result<void> EditorPreviewViewport::BuildBanner() noexcept {
    auto label =
        ui::MakePlainLabel(allocator_, shaper_, Text::FromValue(StringView()), ui::NormalFontSize);
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    label.Value()->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::White));
    if (auto shortened =
            ui::EnableEllipsis(*label.Value(), allocator_, shaper_, ui::NormalFontSize);
        !shortened) {
        return shortened;
    }

    auto banner = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!banner) {
        return Result<void>::Failure(banner.Error());
    }

    Result<void> built =
        banner.Value()->Construct({.content = label.Value(),
                                   .padding = PreviewBannerPadding,
                                   .desiredSize = Vec2{0.0f, PreviewBannerHeight},
                                   .horizontalAlignment = ui::StackAlignment::Center,
                                   .verticalAlignment = ui::StackAlignment::Center});
    if (built) {
        built = banner.Value()->SetStyleBrush(ui::StyleBrush::Color(ui::ThemeSlot::Primary));
    }

    if (!built) {
        return built;
    }

    banner_ = Move(banner.Value());
    bannerLabel_ = Move(label.Value());
    banner_->SetVisibility(ui::Visibility::Collapsed);
    return Result<void>::Success();
}

void EditorPreviewViewport::SetBanner(Text&& text) noexcept {
    if (!banner_) {
        return;
    }

    bool isShown = !text.IsEmpty();
    if (isShown) {
        if (auto bound = ui::BindPlainLabel(*bannerLabel_, shaper_, Move(text), ui::NormalFontSize);
            !bound) {
            isShown = false;
            Log::Warning(LogEditorViewport, "The preview banner could not be shown ({Error})",
                         ErrorCodeName(bound.Error()));
        }
    }

    // 띠를 눌러도 viewport가 받는다.
    banner_->SetVisibility(isShown ? ui::Visibility::HitTestInvisible : ui::Visibility::Collapsed);
}

bool EditorPreviewViewport::IsBannerShown() const noexcept {
    return banner_ && banner_->GetVisibility() != ui::Visibility::Collapsed;
}

Result<void> EditorPreviewViewport::BuildAlert() noexcept {
    auto strip = UniquePtr<PreviewAlertStrip>::TryMake(allocator_, allocator_, shaper_);
    if (!strip) {
        return Result<void>::Failure(strip.Error());
    }

    if (auto built = strip.Value()->Build(); !built) {
        return built;
    }

    alert_ = Move(strip.Value());
    return Result<void>::Success();
}

void EditorPreviewViewport::SetAlert(EditorPreviewAlert&& alert) noexcept {
    if (!alert_) {
        return;
    }

    if (auto shown = alert_->Show(Move(alert)); !shown) {
        Log::Warning(LogEditorViewport, "The preview alert could not be shown ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

bool EditorPreviewViewport::IsAlertShown() const noexcept {
    return alert_ && alert_->IsShown();
}

Result<void> EditorPreviewViewport::BuildCornerBox(CornerBox& corner,
                                                   text::TextAlignment alignment) noexcept {
    auto made = MakeViewportTextBox(allocator_, shaper_, PreviewNoticeMinimum);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    corner.box = Move(made.Value().box);
    corner.label = Move(made.Value().label);
    // 좁은 창에서도 글이 잘리지 않게 놓인 폭에서 줄을 나눈다. 글이 상자를 가득 채워야 창이 다시
    // 넓어질 때 줄이 돌아온다.
    corner.box->SetContentAlignment(ui::StackAlignment::Fill, ui::StackAlignment::Fill);
    if (auto padded = corner.box->SetPadding(PreviewNoticePadding); !padded) {
        return padded;
    }

    return corner.label->SetLayoutOptions(0.0f, alignment, true);
}

Vec2 EditorPreviewViewport::CornerSize(const CornerBox& corner, float available) const noexcept {
    const Vec4 padding = PreviewNoticePadding;
    const float inner = math::Max(available - padding.x - padding.z, 0.0f);
    const Vec2 text = corner.label->MeasureText(inner);
    return {math::Min(math::Ceil(text.x) + padding.x + padding.z, available),
            math::Max(text.y + padding.y + padding.w, PreviewNoticeMinimum.y)};
}

void EditorPreviewViewport::SetCorner(CornerBox& corner, Text&& text) noexcept {
    corner.hasText = !text.IsEmpty();
    if (!corner.label) {
        return;
    }

    if (corner.hasText) {
        if (auto bound = ui::BindPlainLabel(*corner.label, shaper_, Move(text), ui::NormalFontSize);
            !bound) {
            corner.hasText = false;
            Log::Warning(LogEditorViewport, "The preview text could not be shown ({Error})",
                         ErrorCodeName(bound.Error()));
        }
    }

    UpdateCornerVisibility(corner);
}

bool EditorPreviewViewport::IsNoticeShown() const noexcept {
    return notice_.box && notice_.box->GetVisibility() != ui::Visibility::Collapsed;
}

bool EditorPreviewViewport::IsCornerTextShown() const noexcept {
    return cornerText_.box && cornerText_.box->GetVisibility() != ui::Visibility::Collapsed;
}

void EditorPreviewViewport::UpdateCornerVisibility(CornerBox& corner) noexcept {
    corner.box->SetVisibility(corner.hasText && hintShown_ == EditorPreviewHint::None
                                  ? ui::Visibility::HitTestInvisible
                                  : ui::Visibility::Collapsed);
}

Result<void> EditorPreviewViewport::ArrangeCorners(const ui::Geometry& geometry,
                                                   float top) noexcept {
    const float available = math::Max(geometry.size.x - PreviewNoticeMargin * 2.0f, 0.0f);
    const auto place = [&](const CornerBox& corner, bool atRight, float bottom) noexcept {
        const Vec2 size = CornerSize(corner, available);
        const float left =
            atRight ? geometry.size.x - PreviewNoticeMargin - size.x : PreviewNoticeMargin;
        return corner.box->ArrangeIfNeeded(
            geometry.MakeChild(size, PreviewOffset(left, math::Max(bottom - size.y, top)), {}, {}));
    };

    float noticeBottom = geometry.size.y - PreviewNoticeMargin;
    Result<void> arranged = Result<void>::Success();
    if (IsCornerTextShown()) {
        arranged = place(cornerText_, true, noticeBottom);
        const Vec2 corner = CornerSize(cornerText_, available);
        if (IsNoticeShown() &&
            CornerSize(notice_, available).x + PreviewNoticeMargin + corner.x > available) {
            noticeBottom -= corner.y + PreviewNoticeMargin;
        }
    }

    if (arranged && IsNoticeShown()) {
        arranged = place(notice_, false, noticeBottom);
    }

    return arranged;
}

Result<void> EditorPreviewViewport::SetReplacement(SharedPtr<ui::Element> view,
                                                   SharedPtr<ui::Element> toolBar) noexcept {
    if (!view != !toolBar) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    ShowReplacement(false);
    if (replacement_) {
        (void)RemoveChild(*replacement_);
        (void)RemoveChild(*replacementBar_);
        replacement_.Reset();
        replacementBar_.Reset();
    }

    if (!view) {
        return Result<void>::Success();
    }

    view->SetVisibility(ui::Visibility::Collapsed);
    toolBar->SetVisibility(ui::Visibility::Collapsed);
    // 안내 글과 띠는 새 화면보다 위에 그린다.
    if (auto added = TryInsertChild(ReplacementChildIndex, view); !added) {
        return added;
    }

    if (auto added = TryAddChild(toolBar); !added) {
        (void)RemoveChild(*view);
        return added;
    }

    replacement_ = Move(view);
    replacementBar_ = Move(toolBar);
    return Result<void>::Success();
}

void EditorPreviewViewport::ShowReplacement(bool isShown) noexcept {
    if (isReplaced_ == isShown || !replacement_) {
        return;
    }

    // 눌린 키의 뗌은 바뀐 화면이 받지 않는다.
    EndRigDrag();
    OnViewFocusLost();
    dropHint_.Reset(*this);
    isReplaced_ = isShown;
    const ui::Visibility scene = isShown ? ui::Visibility::Collapsed : ui::Visibility::Visible;
    const ui::Visibility other = isShown ? ui::Visibility::Visible : ui::Visibility::Collapsed;
    view_->SetVisibility(scene);
    toolBarHost_->SetVisibility(scene);
    replacement_->SetVisibility(other);
    replacementBar_->SetVisibility(other);
    if (!isShown) {
        view_->RequestRedraw();
    }

    UpdateHint();
    InvalidateLayout();
}

const ui::CommandList* EditorPreviewViewport::Commands() const noexcept {
    return commands_.Get();
}

EditorViewportSnap EditorPreviewViewport::CurrentSnap() const noexcept {
    return args_.settings != nullptr ? snapping_.Current() : EditorViewportSnap{};
}

float EditorPreviewViewport::GizmoScale() const noexcept {
    return args_.settings != nullptr ? snapping_.GizmoScale() : 1.0f;
}

void EditorPreviewViewport::OnSettingsSynced() noexcept {
    // Realtime이 꺼져도 바꾼 기즈모 크기가 바로 보인다.
    if (shownGizmoScale_ != snapping_.GizmoScale()) {
        shownGizmoScale_ = snapping_.GizmoScale();
        view_->RequestRedraw();
    }
}

bool EditorPreviewViewport::GiveSnapKey(const EditorViewportKey& key) noexcept {
    const EditorViewportGizmoModes* const modes = tool_ != nullptr ? tool_->GizmoModes() : nullptr;
    if (args_.settings == nullptr || modes == nullptr || !commands_) {
        return false;
    }

    EditorViewportGizmoMode mode = EditorViewportGizmoMode::Select;
    for (const EditorViewportGizmoModeCommand& command : EditorViewportGizmoModeCommands) {
        if (modes->IsModeActive(command.mode)) {
            mode = command.mode;
        }
    }

    return snapKeys_.OnKey(key, *commands_, mode, platform::MonotonicNanoseconds());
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
    // Use Defaults는 레벨과 게임 viewport에만 있다(37.20절 3 — UE LevelViewport 명령).
    list.Value()->Unmap(EditorViewportUseDefaultShowFlagsCommand);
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
        mapped = MapSceneCommands(*list.Value());
    }

    if (mapped && args_.settings != nullptr) {
        mapped = MapEditorViewportSnapCommands(*list.Value(), snapping_);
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

Result<void> EditorPreviewViewport::MapSceneCommands(ui::CommandList& list) noexcept {
    EditorPreviewViewport* self = this;
    // 장면의 상태 하나를 뒤집어 프로필의 flag에 저장하는 명령이다. isOn과 set은 장면을 받는다.
    const auto mapToggle = [self, &list](Guid command, bool PreviewRigState::* flag, auto isOn,
                                         auto set) noexcept {
        return list.Map(
            command, {.execute = Delegate<void()>::CreateLambda([self, flag, isOn, set]() noexcept {
                          const bool on = !isOn(*self->scene_);
                          set(*self->scene_, on);
                          if (Optional<PreviewRigState> rig = self->StoredRig()) {
                              rig.Value().*flag = on;
                              self->StoreRig(rig.Value());
                          }

                          self->view_->RequestRedraw();
                      }),
                      .canExecute = Delegate<bool()>::CreateLambda(
                          [self]() noexcept { return self->scene_ != nullptr; }),
                      .isChecked = Delegate<bool()>::CreateLambda([self, isOn]() noexcept {
                          return self->scene_ != nullptr && isOn(*self->scene_);
                      })});
    };
    Result<void> mapped = mapToggle(
        EditorViewportToggleFloorCommand, &PreviewRigState::showFloor,
        [](const EditorPreviewScene& scene) noexcept { return scene.IsFloorVisible(); },
        [](EditorPreviewScene& scene, bool on) noexcept { scene.SetFloorVisible(on); });
    if (mapped) {
        mapped = mapToggle(
            EditorViewportToggleEnvironmentCommand, &PreviewRigState::showEnvironment,
            [](const EditorPreviewScene& scene) noexcept { return scene.IsEnvironmentVisible(); },
            [](EditorPreviewScene& scene, bool on) noexcept { scene.SetEnvironmentVisible(on); });
    }

    if (mapped) {
        mapped = mapToggle(
            EditorViewportTogglePostProcessingCommand, &PreviewRigState::postProcessing,
            [](const EditorPreviewScene& scene) noexcept {
                return scene.IsPostProcessingEnabled();
            },
            [](EditorPreviewScene& scene, bool on) noexcept {
                if (auto set = scene.SetPostProcessingEnabled(on); !set) {
                    Log::Warning(LogEditorViewport,
                                 "The preview post processing could not be changed ({Error})",
                                 ErrorCodeName(set.Error()));
                }
            });
    }

    const auto mapStep = [self, &list](Guid command, int32 step) noexcept {
        return list.Map(command, {.execute = Delegate<void()>::CreateLambda(
                                      [self, step]() noexcept { self->StepProfile(step); }),
                                  .canExecute = Delegate<bool()>::CreateLambda([self]() noexcept {
                                      return self->CanSelectProfile() &&
                                             self->ProfileSettings()->profiles.Size() >=
                                                 MinimumProfilesToStep;
                                  })});
    };
    if (mapped) {
        mapped = mapStep(EditorViewportNextProfileCommand, 1);
    }

    return mapped ? mapStep(EditorViewportPreviousProfileCommand, -1) : Move(mapped);
}

void EditorPreviewViewport::SetOpenSettings(Delegate<void()>&& open) noexcept {
    openSettings_ = Move(open);
}

void EditorPreviewViewport::OpenSettings() noexcept {
    if (openSettings_.IsBound()) {
        openSettings_.Execute();
    }
}

const AssetPreviewSettings* EditorPreviewViewport::ProfileSettings() const noexcept {
    return scene_ != nullptr ? FindPreviewSettings(scene_->Settings()) : nullptr;
}

bool EditorPreviewViewport::CanSelectProfile() const noexcept {
    return args_.profiles != nullptr && ProfileSettings() != nullptr;
}

void EditorPreviewViewport::SelectProfile(usize index) noexcept {
    if (!CanSelectProfile()) {
        return;
    }

    // 끌던 조명은 지금 프로필의 것이다.
    EndRigDrag();
    if (auto selected = args_.profiles->SelectPreviewProfile(*scene_->Settings(), index);
        !selected) {
        Log::Warning(LogEditorViewport, "The preview profile could not be selected ({Error})",
                     ErrorCodeName(selected.Error()));
    }

    view_->RequestRedraw();
}

void EditorPreviewViewport::StepProfile(int32 step) noexcept {
    const AssetPreviewSettings* settings = ProfileSettings();
    if (settings == nullptr || settings->profiles.IsEmpty()) {
        return;
    }

    const int32 count = static_cast<int32>(settings->profiles.Size());
    const int32 next = static_cast<int32>(SelectedPreviewProfileIndex(*settings)) + step;
    SelectProfile(static_cast<usize>((next % count + count) % count));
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
    if (built) {
        built = toolBar.Value()->SetStyleName(ui::ViewportToolBarStyleName);
    }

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
    const ui::Element* bar = isReplaced_ ? replacementBar_.Get() : toolBarHost_.Get();
    return bar != nullptr ? Vec2{0.0f, bar->GetDesiredSize().y} : Vec2{};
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
    ui::Element& shownBar = isReplaced_ ? *replacementBar_ : *toolBarHost_;
    ui::Element& shownView = isReplaced_ ? *replacement_ : *view_;
    const float desired = shownBar.GetDesiredSize().y;
    const float bar = desired < geometry.size.y ? desired : geometry.size.y;
    const float below = geometry.size.y - bar;
    Result<void> arranged =
        shownBar.ArrangeIfNeeded(geometry.MakeChild({width, bar}, PreviewOffset(0, 0), {}, {}));
    if (arranged) {
        arranged = shownView.ArrangeIfNeeded(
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

    if (arranged && hint_.box->GetVisibility() != ui::Visibility::Collapsed) {
        const Vec2 size = CornerSize(hint_, math::Max(width - PreviewNoticeMargin * 2.0f, 0.0f));
        arranged = hint_.box->ArrangeIfNeeded(geometry.MakeChild(
            size, PreviewOffset((width - size.x) * 0.5f, bar + (below - size.y) * 0.5f), {}, {}));
    }

    if (!arranged) {
        return arranged;
    }

    const Result<float> top = ArrangeStrips(geometry, bar);
    return top ? ArrangeCorners(geometry, top.Value()) : Result<void>::Failure(top.Error());
}

Result<float> EditorPreviewViewport::ArrangeStrips(const ui::Geometry& geometry,
                                                   float top) noexcept {
    ui::Element* const strips[] = {IsBannerShown() ? banner_.Get() : nullptr,
                                   IsAlertShown() ? alert_->Root().Get() : nullptr};
    for (ui::Element* strip : strips) {
        if (strip == nullptr) {
            continue;
        }

        const float height =
            math::Min(strip->GetDesiredSize().y, math::Max(geometry.size.y - top, 0.0f));
        if (auto arranged = strip->ArrangeIfNeeded(
                geometry.MakeChild({geometry.size.x, height}, PreviewOffset(0, top), {}, {}));
            !arranged) {
            return Result<float>::Failure(arranged.Error());
        }

        top += height;
    }

    return Result<float>::Success(top);
}

EditorPreviewHint EditorPreviewViewport::CurrentHint() const noexcept {
    if (!problem_.IsEmpty()) {
        return EditorPreviewHint::Problem;
    }

    if (isReplaced_) {
        return isPreparing_ ? EditorPreviewHint::Preparing : EditorPreviewHint::None;
    }

    if (scene_ == nullptr || !registration_.IsActive()) {
        return EditorPreviewHint::Unavailable;
    }

    return isPreparing_ || (framePending_ && !view_->HasSceneImage()) ? EditorPreviewHint::Preparing
                                                                      : EditorPreviewHint::None;
}

void EditorPreviewViewport::UpdateHint() noexcept {
    if (!hint_.box) {
        return;
    }

    const EditorPreviewHint shown = CurrentHint();
    if (shown == hintShown_ && shown != EditorPreviewHint::None) {
        return;
    }

    if (shown != EditorPreviewHint::None) {
        Result<void> bound =
            shown == EditorPreviewHint::Problem
                ? ui::BindPlainLabel(*hint_.label, shaper_, problem_, ui::NormalFontSize)
                : ui::BindPlainLabel(*hint_.label, shaper_,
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
    hint_.box->SetVisibility(shown != EditorPreviewHint::None ? ui::Visibility::HitTestInvisible
                                                              : ui::Visibility::Collapsed);
    UpdateCornerVisibility(notice_);
    UpdateCornerVisibility(cornerText_);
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
    if (scene_ == nullptr || isReplaced_ || !IsOnScreen()) {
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

    if (shownSettings_ != scene_->SettingsRevision()) {
        // 프로필 메뉴의 설명이 프로필 이름을 보인다.
        shownSettings_ = scene_->SettingsRevision();
        RefreshToolBar();
        view_->RequestRedraw();
    }

    // Realtime이 꺼져도 도는 조명은 보인다.
    const bool isRotating = scene_->IsLightingRotating();
    view_->SetKeepsDrawing(isRotating);
    if (isRotating) {
        view_->RequestRedraw();
    }

    // 편집 view라야 격자(DrawSceneViewElements)를 받는다. 광원 아이콘은 편집 World에만 생기므로
    // 미리보기에는 보이지 않는다.
    if (!view_->FillView(view, id, true)) {
        return false;
    }

    if (!scene_->IsPostProcessingEnabled()) {
        TurnOffPreviewPostProcessing(view);
    }

    return true;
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

void EditorPreviewViewport::OnWorldFrameStarting() noexcept {
    if (scene_ != nullptr) {
        ShareEditorViewportView(scene_->GetWorld(), view_->Navigation().Camera(),
                                view_->PixelSize());
    }
}

void EditorPreviewViewport::OnSceneChanged() noexcept {
    view_->RequestRedraw();
}

Result<void> EditorPreviewViewport::DrawSceneViewElements(const render::ViewDesc& view,
                                                          SceneViewElements& out) noexcept {
    lastGridLines_ = 0;
    if (drag_ == RigDrag::Light) {
        if (auto added = AppendLightArrow(out); !added) {
            return added;
        }
    }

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
    if (isReplaced_) {
        return Element::OnKeyEvent(key);
    }

    const bool down = key.input.type == input::InputEventType::KeyDown;
    const bool up = key.input.type == input::InputEventType::KeyUp;
    const bool plain = !key.chord.control && !key.chord.alt && !key.chord.shift;
    // K·L은 끌기의 뜻을 바꾼다(UE Sky·Light Rotation interaction). 뗌은 수정키와 무관하게 받는다.
    // 끄는 도중에 떼면 거기서 끝난다.
    if (key.input.key == input::Key::K && (up || (down && plain))) {
        skyKeyDown_ = down;
        if (up && drag_ == RigDrag::Sky) {
            EndRigDrag();
        }

        return ui::KeyReply::Handled();
    }

    if (key.input.key == input::Key::L && (up || (down && plain))) {
        lightKeyDown_ = down;
        if (up && drag_ == RigDrag::Light) {
            EndRigDrag();
        }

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
    snapKeys_.Cancel();
    if (tool_ != nullptr) {
        tool_->OnViewFocusLost();
    }
}

bool EditorPreviewViewport::OnKey(const EditorViewportKey& key) noexcept {
    // 스냅 키가 쥔 키의 되풀이와 뗌은 도구에 가지 않는다.
    if ((!key.down || key.repeat) && GiveSnapKey(key)) {
        return true;
    }

    return (tool_ != nullptr && tool_->OnKey(key)) || (key.down && GiveSnapKey(key));
}

bool EditorPreviewViewport::OnPress(const EditorViewportPointer& pointer) noexcept {
    if (scene_ == nullptr) {
        return false;
    }

    if (!skyKeyDown_ && !lightKeyDown_) {
        if (tool_ == nullptr || pointer.button != EditorViewportButton::Left) {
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
    dragTurned_ = false;
    dragPixel_ = pointer.pixel;
    scene_->SetLightingRotationPaused(true);
    view_->RequestRedraw();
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

    dragTurned_ = true;
    view_->RequestRedraw();
}

void EditorPreviewViewport::OnRelease(const EditorViewportPointer& pointer) noexcept {
    EndRigDrag();
    if (toolPress_) {
        toolPress_ = false;
        tool_->OnRelease(pointer);
    }
}

void EditorPreviewViewport::OnPressLost() noexcept {
    EndRigDrag();
    if (toolPress_) {
        toolPress_ = false;
        tool_->OnPressLost();
    }
}

void EditorPreviewViewport::EndRigDrag() noexcept {
    if (drag_ == RigDrag::None) {
        return;
    }

    drag_ = RigDrag::None;
    if (dragTurned_) {
        if (Optional<PreviewRigState> rig = StoredRig()) {
            const PreviewRigState shown = scene_->Rig();
            rig.Value().lightPitch = shown.lightPitch;
            rig.Value().lightYaw = shown.lightYaw;
            rig.Value().skyRotation = shown.skyRotation;
            StoreRig(rig.Value());
        }
    }

    if (scene_ != nullptr) {
        scene_->SetLightingRotationPaused(false);
    }

    // 화살표를 지운다.
    view_->RequestRedraw();
}

Optional<PreviewRigState> EditorPreviewViewport::StoredRig() const noexcept {
    const AssetPreviewProfile* profile =
        scene_ != nullptr ? ConfiguredPreviewProfile(scene_->Settings()) : nullptr;
    return profile != nullptr ? Optional<PreviewRigState>(PreviewRigOf(*profile))
                              : Optional<PreviewRigState>();
}

void EditorPreviewViewport::StoreRig(const PreviewRigState& rig) noexcept {
    config::ConfigContext* settings = scene_ != nullptr ? scene_->Settings() : nullptr;
    if (args_.profiles == nullptr || settings == nullptr) {
        return;
    }

    if (auto stored = args_.profiles->StorePreviewRig(*settings, rig); !stored) {
        Log::Warning(LogEditorViewport,
                     "The preview lighting could not be saved in the profile ({Error})",
                     ErrorCodeName(stored.Error()));
    }
}

Result<void> EditorPreviewViewport::AppendLightArrow(SceneViewElements& out) const noexcept {
    const Optional<EditorViewportProjection> projection =
        EditorViewportProjection::Make(view_->Navigation().Camera(), view_->PixelSize());
    if (scene_ == nullptr || !projection) {
        return Result<void>::Success();
    }

    auto color = scene_->GetWorld().With<DirectionalLightComponent>(
        scene_->DirectionalLight(),
        [](DirectionalLightComponent& light) noexcept { return light.LightColor(); });
    if (!color) {
        return Result<void>::Failure(color.Error());
    }

    return AppendPreviewLightArrow(
        *projection, dragPixel_,
        Rotator<double>(scene_->LightPitch(), scene_->LightYaw(), 0.0).ToQuaternion(),
        color.Value(), out);
}

const AssetDragItem*
EditorPreviewViewport::AcceptedItem(const AssetDragOperation& operation) const noexcept {
    if (!assetDrop_.accepts.IsBound() || !assetDrop_.drop.IsBound()) {
        return nullptr;
    }

    for (const AssetDragItem& item : operation.Items()) {
        if (!item.asset.IsNull() && assetDrop_.accepts.Execute(item)) {
            return &item;
        }
    }

    return nullptr;
}

ui::DragOverReply EditorPreviewViewport::OnDragOver(const ui::DragEvent& event) noexcept {
    auto* operation = ui::DragOperationCast<AssetDragOperation>(event.operation.Get());
    if (operation == nullptr || isReplaced_ || !assetDrop_.accepts.IsBound()) {
        return ui::DragOverReply::Unhandled;
    }

    const ui::DragOverReply verdict =
        AcceptedItem(*operation) != nullptr ? ui::DragOverReply::Accept : ui::DragOverReply::Reject;
    operation->SetVerdict(verdict);
    return dropHint_.Set(*this, verdict);
}

void EditorPreviewViewport::OnDragLeave(const ui::DragEvent& event) noexcept {
    dropHint_.Reset(*this);
    if (auto* operation = ui::DragOperationCast<AssetDragOperation>(event.operation.Get())) {
        operation->SetVerdict(ui::DragOverReply::Unhandled);
    }
}

bool EditorPreviewViewport::OnDrop(const ui::DragEvent& event) noexcept {
    dropHint_.Reset(*this);
    const auto* operation = ui::DragOperationCast<AssetDragOperation>(event.operation.Get());
    const AssetDragItem* item =
        operation != nullptr && !isReplaced_ ? AcceptedItem(*operation) : nullptr;
    if (item == nullptr) {
        return false;
    }

    assetDrop_.drop.Execute(*item);
    return true;
}

void EditorPreviewViewport::ApplyStyles(const ui::UiHostServices& host) noexcept {
    dropHint_.ApplyStyles(host);
}

Result<void> EditorPreviewViewport::OnPaintOverlay(ui::PaintList& list,
                                                   int32 layer) const noexcept {
    return dropHint_.Paint(list, layer, GetGeometry());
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
