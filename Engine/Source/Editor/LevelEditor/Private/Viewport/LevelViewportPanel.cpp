#include "LevelViewportPanel.h"

#include "../LevelEditorLog.h"
#include "../LevelEditorTryoutKeys.h"
#include "../Modes/LevelModeCommands.h"
#include "../Outliner/OutlinerLevelTarget.h"
#include "../Placement/PlacementMenus.h"
#include "../Selection/LevelCommandMapping.h"
#include "../Selection/LevelEditorCommands.h"
#include "../Selection/LevelSelectionDelete.h"
#include "../Selection/LevelSelectionDuplicate.h"
#include "../Selection/SimulationKeeping.h"
#include "LevelViewportFocus.h"
#include "LevelViewportGizmo.h"
#include "LevelViewportInteraction.h"
#include "LevelViewportLegendView.h"
#include "LevelViewportPreferences.h"
#include "LevelViewportSocketSnap.h"
#include "LevelViewportToolbar.h"
#include "LevelViewportTracker.h"
#include "LevelViewportTransition.h"

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Documents/EditDocumentGate.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/LevelSelectionFocusBox.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/DragDrop/AssetDragOperation.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Menus/ShellMenuToolBar.h>
#include <EditorFramework/Rendering/SceneViewRegistry.h>
#include <EditorFramework/Rendering/ShellSceneRendering.h>
#include <EditorFramework/Shell/ShellLightingState.h>
#include <EditorFramework/Shell/ShellLightingViews.h>
#include <EditorFramework/Shell/ShellNavigationState.h>
#include <EditorFramework/Shell/ShellTryoutState.h>
#include <EditorViewport/EditorViewportCommands.h>
#include <EditorViewport/EditorViewportGizmoGuideView.h>
#include <EditorViewport/EditorViewportGrid.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <EditorViewport/EditorViewportSnapCommands.h>
#include <EditorViewport/EditorViewportViewCommands.h>
#include <EditorViewport/EditorViewportWorldView.h>
#include <EditorViewport/Modes/EditorMode.h>
#include <EditorViewport/Modes/EditorModeCall.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <LevelEditor/LevelEditorIds.h>
#include <EditorViewport/EditorViewportSettings.generated.h>
#include <Platform/File.h>
#include <PlatformWindow/RemoteSession.h>
#include <UiCore/DragEvent.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/ToolBarStyle.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiWorld/DebugTextLayer.h>

namespace rocks::editor {

namespace {

// viewport 칸 가운데 안내 글이다(37.12절 5).
constexpr TextLiteral LevelViewportNoLevelHint =
    Loc("LevelEditor.Viewport.NoLevel", "Open a level to view it here.");
// 조종을 놓은 동안 게임에 열린 레벨이 없을 때다(맵을 옮기는 중이거나 옮기지 못했다).
constexpr TextLiteral LevelViewportNoGameLevelHint =
    Loc("LevelEditor.Viewport.NoGameLevel", "The game has no level open.");
// 장면 연결이 없을 때다(STD193 — 편집기 에셋 소스가 있어야 장면을 그린다).
constexpr TextLiteral LevelViewportNoSceneHint =
    Loc("LevelEditor.Viewport.NoScene", "Scene rendering needs the editor asset source");

// 구운 조명이 낡았다는 알림이다(Docs/Design/Ignis 14.16.7절 — UE "LIGHTING NEEDS TO BE REBUILT").
constexpr TextLiteral LevelViewportRebuildLightingText =
    Loc("LevelEditor.Viewport.RebuildLighting",
        "LIGHTING NEEDS TO BE REBUILT ({N, plural, one {# unbuilt object} other {# unbuilt "
        "objects}})");
// navmesh가 낡았다는 알림이다(Docs/Design/Navigation 15.7절 — UE "NAVMESH NEEDS TO BE REBUILT").
constexpr TextLiteral LevelViewportRebuildNavigationText =
    Loc("LevelEditor.Viewport.RebuildNavigation", "NAVMESH NEEDS TO BE REBUILT");
// 알림과 viewport 왼쪽 위 모서리 사이다.
constexpr float LevelViewportNoticeMargin = 8.0f;
// 알림 바탕 상자다. 격자선이나 밝은 장면 위에서도 글이 읽힌다(UE는 바탕 없이 글자만 그린다).
constexpr Vec4 LevelViewportNoticePadding{8.0f, 4.0f, 8.0f, 4.0f};
constexpr float LevelViewportNoticeRadius = 4.0f;
constexpr float LevelViewportNoticeOpacity = 0.85f;

// 다른 패널(Outliner)에서 넘겨 받는 명령이다(37.17절 2 — 선택에 쓰는 것만, viewport 자체를
// 바꾸는 보기 종류·보기 모드·Realtime·격자는 넣지 않는다).
constexpr Guid LevelViewportForwardedCommands[] = {
    EditorViewportFrameSelectedCommand,
    EditorViewportSelectModeCommand,
    EditorViewportTranslateModeCommand,
    EditorViewportRotateModeCommand,
    EditorViewportScaleModeCommand,
    EditorViewportCycleGizmoModeCommand,
    EditorViewportCycleCoordinateSystemCommand,
    EditorViewportLocationGridSnapCommand,
    EditorViewportRotationGridSnapCommand,
    EditorViewportScaleGridSnapCommand,
    EditorViewportActorSnappingCommand,
};

// Show 메뉴에서 Grid 뒤에 오는 명령이다(37.19절).
constexpr Guid LevelViewportShowFlags[] = {LevelEditorToggleNavigationCommand};

// 소켓의 마름모에서 이만큼(96 DPI 픽셀) 벗어나 눌러도 누른 것이다(UE HitProxySize).
constexpr double LevelViewportSocketReach = 5.0;

// 왼쪽 위 원점 배치 변환이다(x, y만큼 옮긴다).
ui::AffineTransform2D LevelViewportOffset(float x, float y) noexcept {
    return {1, 0, 0, 1, x, y};
}

// 왼쪽 위 알림 하나를 숨긴 채로 만든다.
Result<void> MakeViewportNotice(Allocator& allocator, const SharedPtr<ui::TextShaper>& shaper,
                                const TextLiteral& text, SharedPtr<ui::TextLabel>& label,
                                SharedPtr<ui::Frame>& box) noexcept {
    auto madeLabel = ui::MakePlainLabel(allocator, shaper, Text(text), ui::NormalFontSize);
    if (!madeLabel) {
        return Result<void>::Failure(madeLabel.Error());
    }

    auto madeBox = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    if (!madeBox) {
        return Result<void>::Failure(madeBox.Error());
    }

    label = Move(madeLabel.Value());
    label->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::AccentRed));
    box = Move(madeBox.Value());
    if (auto built = box->Construct({.content = label, .padding = LevelViewportNoticePadding});
        !built) {
        return built;
    }

    box->SetVisibility(ui::Visibility::Collapsed);
    ui::StyleBrush background =
        ui::StyleBrush::RoundedBox(ui::ThemeSlot::Panel, LevelViewportNoticeRadius);
    background.opacity = LevelViewportNoticeOpacity;
    return box->SetStyleBrush(background);
}

} // namespace

LevelViewportPanel::LevelViewportPanel(Allocator& allocator, EditorLevelSession& session,
                                       SharedPtr<ui::TextShaper> shaper,
                                       const LevelViewportPanelArgs& args) noexcept
    : Element(allocator), allocator_(allocator), session_(session), worldSource_(&session),
      shaper_(Move(shaper)), args_(args), toolbarContext_{this}, deletion_(allocator),
      snapping_(allocator), picking_(allocator), actorMenu_(allocator), outline_(allocator),
      navigationDisplay_(allocator), assetDrop_(allocator, MakeDropArgs()),
      dropPreview_(allocator, MakeDropArgs()) {
    views_ = args_.views != nullptr ? args_.views
                                    : (args_.scenes != nullptr ? &args_.scenes->Views() : nullptr);
}

LevelViewportAssetDropArgs LevelViewportPanel::MakeDropArgs() noexcept {
    return {.kinds = args_.kinds,
            .tryout = args_.tryout,
            .target = Delegate<OutlinerEditTarget()>::CreateLambda(
                [this]() noexcept { return MakeOutlinerLevelTarget(allocator_, *worldSource_); }),
            .placed = Delegate<void(Span<const AssetId>)>::CreateLambda(
                [this](Span<const AssetId> assets) noexcept {
                    if (args_.placement != nullptr) {
                        args_.placement->RememberDroppedAssets(PlacementContext(), assets);
                    }
                }),
            .snapping = args_.settings != nullptr ? &snapping_ : nullptr};
}

LevelEditorMenuContext LevelViewportPanel::PlacementContext() noexcept {
    return {.levels = &session_,
            .types = session_.Types(),
            .settings = args_.settings,
            .tryout = args_.tryout,
            .assets = args_.assets,
            .kinds = args_.kinds};
}

LevelViewportPanel::~LevelViewportPanel() noexcept {
    // 게임 화면이 여기 있으면 떼어 다른 자리로 보낸다(요소가 살아 있는 동안 — 53.3절).
    if (slotted_) {
        args_.tryoutViewports->Remove(*this);
    }

    // 37.12절 5 순서: 관찰자 해제 → view 토큰 → 툴바 → 요소.
    if (listening_) {
        worldSource_->RemoveListener(*this);
    }

    if (synced_.IsValid()) {
        (void)args_.settings->OnSynced().Remove(synced_);
    }

    if (unbuiltChanged_.IsValid()) {
        (void)args_.lighting->OnUnbuiltCountChanged().Remove(unbuiltChanged_);
    }

    if (args_.lightingViews != nullptr) {
        (void)args_.lightingViews->OnTexelStatesChanged().Remove(texelStatesChanged_);
        args_.lightingViews->RemoveViewport(this);
    }

    if (needsNavigationChanged_.IsValid()) {
        (void)args_.navigation->OnNeedsRebuildChanged().Remove(needsNavigationChanged_);
    }

    actorMenu_.CloseEditConfirm();
    if (contextMenu_) {
        contextMenu_->DisconnectMenu();
    }

    registration_.Reset();
    toolBar_.Reset();
    if (viewport_) {
        // 요소는 트리가 더 쥘 수 있다 — 이 패널을 가리키는 처리기·입력 hook을 먼저 푼다.
        viewport_->SetOnRealtimeChanged({});
        viewport_->SetOnExposureCommitted({});
        viewport_->SetOnShowOptionChanged({});
        viewport_->SetOnViewChanged({});
        viewport_->SetOnCameraChanged({});
        if (interaction_) {
            interaction_->SetOnModeInput({});
        }

        // 활성 모드가 이 viewport에서 받은 누름·키·hover를 끝낸다.
        viewport_->SetInteraction(nullptr);
        if (interaction_) {
            interaction_->OnHover({});
        }
    }

    if (watchingModes_) {
        args_.modes->RemoveListener(*this);
    }

    modeTimer_.Reset();

    picking_.SetOnPicked({});
    picking_.SetOnMenu({});
    interaction_.Reset();
    gizmo_.Reset();
    assetDrop_.Clear();
    dropPreview_.End();
    // 외곽선 표시를 거둔다(레벨이 열린 채 패널이 닫힘 — 다시 그리기 처리기는 먼저 푼다).
    outline_.SetOnChanged({});
    outline_.Unbind();
    picking_.Bind(nullptr, nullptr, nullptr);
    if (World* world = worldSource_->GetWorld(); world != nullptr) {
        ForgetEditorViewportView(*world);
    }

    if (tracked_) {
        args_.tracker->Remove(*this);
    }

    if (preferencesAttached_) {
        args_.preferences->Release();
    }
}

Result<void> LevelViewportPanel::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (args_.tryoutWorld != nullptr) {
        auto worldView = UniquePtr<EditorWorldView>::TryMake(allocator_, allocator_, session_,
                                                             *args_.tryoutWorld);
        if (!worldView) {
            return Result<void>::Failure(worldView.Error());
        }

        if (auto ready = worldView.Value()->Initialize(); !ready) {
            return ready;
        }

        // 조종을 놓을 때만 게임 World를 본다.
        worldView.Value()->Choose(EditorWorldChoice::Editor);
        worldView_ = Move(worldView.Value());
        worldSource_ = worldView_.Get();
    }

    auto viewport = SharedPtr<EditorViewportView>::TryMake(allocator_, allocator_, args_.scenes,
                                                           EditorViewportType::Perspective);
    auto host = SharedPtr<ui::Overlay>::TryMake(allocator_, allocator_);
    auto hint =
        ui::MakePlainLabel(allocator_, shaper_, Text(LevelViewportNoLevelHint), ui::NormalFontSize);
    if (!viewport || !host) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (!hint) {
        return Result<void>::Failure(hint.Error());
    }

    Result<void> noticed = MakeViewportNotice(allocator_, shaper_, LevelViewportRebuildLightingText,
                                              lightingNotice_, lightingNoticeBox_);
    if (noticed) {
        noticed = MakeViewportNotice(allocator_, shaper_, LevelViewportRebuildNavigationText,
                                     navigationNotice_, navigationNoticeBox_);
    }

    if (!noticed) {
        return noticed;
    }

    auto legend = SharedPtr<LevelViewportLegendView>::TryMake(allocator_, allocator_, shaper_);
    if (!legend) {
        return Result<void>::Failure(legend.Error());
    }

    if (auto ready = legend.Value()->Initialize(); !ready) {
        return ready;
    }

    legend_ = Move(legend.Value());
    viewport_ = Move(viewport.Value());
    if (auto set = viewport_->SetInitialOrthoViewMode(render::RenderViewMode::Unlit); !set) {
        return set;
    }

    auto guide = SharedPtr<EditorViewportGizmoGuideView>::TryMake(allocator_, allocator_, shaper_);
    if (!guide) {
        return Result<void>::Failure(guide.Error());
    }

    if (auto ready = guide.Value()->Initialize(); !ready) {
        return ready;
    }

    guide_ = Move(guide.Value());
    if (auto ready = debugTexts_.Initialize(allocator_, shaper_); !ready) {
        return ready;
    }

    auto gizmo =
        UniquePtr<LevelViewportGizmo>::TryMake(allocator_, allocator_, *worldSource_, *viewport_);
    if (!gizmo) {
        return Result<void>::Failure(gizmo.Error());
    }

    gizmo_ = Move(gizmo.Value());
    gizmo_->SetGuideView(guide_.Get());
    gizmo_->SetModes(args_.modes);
    gizmo_->SetNotifications(args_.notifications);
    gizmo_->SetTryout(args_.tryout);
    // 설정이 없는 실행(시험)에는 스냅이 없다. 붙지 못하면 로그에 남고 자기 값을 쓴다.
    if (args_.settings != nullptr) {
        (void)snapping_.Attach(*args_.settings, platform::PhysicalFileSystem());
        gizmo_->SetSnapping(&snapping_);
        gizmo_->SetSnapPointsFading(
            Delegate<void()>::CreateLambda([this]() noexcept { UpdateModeTimer(); }));
    }

    auto interaction =
        UniquePtr<LevelViewportInteraction>::TryMake(allocator_, *viewport_, *gizmo_, args_.modes);
    if (!interaction) {
        return Result<void>::Failure(interaction.Error());
    }

    interaction_ = Move(interaction.Value());
    LevelViewportPanel* picker = this;
    interaction_->SetOnClick(LevelViewportInteraction::ClickHandler::CreateLambda(
        [picker](const EditorViewportClick& click) noexcept { picker->RequestClickPick(click); }));
    interaction_->SetOnMarquee(LevelViewportInteraction::MarqueeHandler::CreateLambda(
        [picker](const EditorViewportMarquee& marquee) noexcept {
            picker->RequestMarqueePick(marquee);
        }));
    picking_.SetOnPicked(LevelViewportPickedHandler::CreateLambda(
        [picker](const EditorViewportClick& click, const EditorPickedItem& item) noexcept {
            return picker->interaction_->OnPicked(click, item);
        }));
    picking_.SetOnMenu(LevelViewportMenuHandler::CreateLambda(
        [picker](const EditorViewportClick& click,
                 const render::EditorPickResult& result) noexcept {
            picker->OpenMenu(click, result);
        }));
    auto contextMenu = ui::MenuAnchor::MakeContextAnchor(allocator_);
    if (!contextMenu) {
        return Result<void>::Failure(contextMenu.Error());
    }

    contextMenu_ = Move(contextMenu.Value());
    contextMenu_->SetMenuFactory(
        ui::MenuAnchor::MenuFactory::CreateRaw(this, &LevelViewportPanel::MakeMenu));
    if (args_.modes != nullptr) {
        interaction_->SetYieldQuery(LevelViewportInteraction::YieldQuery::CreateLambda(
            [picker](const ui::KeyChord& chord) noexcept {
                return picker->YieldsToTryout(chord);
            }));
        interaction_->SetOnModeInput(LevelViewportInteraction::ModeInputHandler::CreateLambda(
            [picker](bool redraw) noexcept {
                if (redraw) {
                    picker->viewport_->RequestRedraw();
                }

                picker->UpdateModeTimer();
            }));
    }

    viewport_->SetInteraction(interaction_.Get());
    // 외곽선 표시가 바뀌면 다음 장면 프레임이 실어야 한다(Realtime이 꺼져도 — 42.9절 5).
    outline_.SetOnChanged(Delegate<void()>::CreateLambda(
        [picker]() noexcept { picker->viewport_->RequestRedraw(); }));
    auto transition = SharedPtr<LevelViewportTransition>::TryMake(allocator_, allocator_);
    if (!transition) {
        return Result<void>::Failure(transition.Error());
    }

    transition_ = Move(transition.Value());
    toolBarHost_ = Move(host.Value());
    auto tryoutBar = SharedPtr<LevelViewportTryoutBar>::TryMake(allocator_, allocator_);
    if (!tryoutBar) {
        return Result<void>::Failure(tryoutBar.Error());
    }

    if (auto ready = tryoutBar.Value()->Initialize({.shaper = shaper_,
                                                    .commands = args_.commands,
                                                    .menus = args_.menus,
                                                    .menuContext = {.levels = &session_,
                                                                    .settings = args_.settings,
                                                                    .tryout = args_.tryout,
                                                                    .assets = args_.assets}});
        !ready) {
        return ready;
    }

    tryoutBar_ = Move(tryoutBar.Value());
    hint_ = Move(hint.Value());
    hint_->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
    hint_->SetVisibility(ui::Visibility::Collapsed);

    // Realtime 초깃값은 처리기를 달기 전에 둔다(시작 값을 다시 저장하지 않는다 — STD197·STD203).
    if (args_.preferences != nullptr && args_.settings != nullptr) {
        // 붙지 못하면 LevelViewportPreferences가 알리고 메모리 값만 쓴다.
        preferencesAttached_ =
            args_.preferences->Attach(*args_.settings, platform::PhysicalFileSystem()).IsOk();
    }

    ApplySavedSettings();
    LevelViewportPanel* self = this;
    viewport_->SetOnRealtimeChanged(EditorViewportView::RealtimeChangedHandler::CreateLambda(
        [self](bool) noexcept { self->SaveViewportSettings(); }));
    viewport_->SetOnExposureCommitted(EditorViewportView::ExposureCommittedHandler::CreateLambda(
        [self]() noexcept { self->SaveViewportSettings(); }));
    viewport_->SetOnShowOptionChanged(EditorViewportView::ShowOptionChangedHandler::CreateLambda(
        [self]() noexcept { self->SaveViewportSettings(); }));
    viewport_->SetOnViewChanged(EditorViewportView::ViewChangedHandler::CreateLambda(
        [self]() noexcept { self->OnViewChanged(); }));
    viewport_->SetOnCameraChanged(EditorViewportView::ViewChangedHandler::CreateLambda(
        [self]() noexcept { self->debugTexts_.Request(); }));

    // 조작 설정을 넣고 바뀌면 다시 읽는다(37.15절 2 — Editor Preferences에서 바꾼 값은 Sync로
    // 들어온다).
    navigationDisplay_.Attach(args_.settings);
    if (args_.settings != nullptr) {
        ApplyControlSettings();
        auto synced = args_.settings->OnSynced().TryAddLambda(
            [self](const config::SyncChanges&) noexcept { self->OnSettingsSynced(); });
        if (!synced) {
            return Result<void>::Failure(synced.Error());
        }

        synced_ = synced.Value();
    }

    if (args_.lighting != nullptr) {
        auto watched = args_.lighting->OnUnbuiltCountChanged().TryAddLambda(
            [self]() noexcept { self->UpdateLightingNotice(); });
        if (!watched) {
            return Result<void>::Failure(watched.Error());
        }

        unbuiltChanged_ = watched.Value();
    }

    if (args_.lightingViews != nullptr) {
        auto watched = args_.lightingViews->OnTexelStatesChanged().TryAddLambda(
            [self]() noexcept { self->UpdateLegendNote(); });
        if (!watched) {
            return Result<void>::Failure(watched.Error());
        }

        texelStatesChanged_ = watched.Value();
    }

    if (args_.navigation != nullptr) {
        auto watched = args_.navigation->OnNeedsRebuildChanged().TryAddLambda(
            [self]() noexcept { self->UpdateNavigationNotice(); });
        if (!watched) {
            return Result<void>::Failure(watched.Error());
        }

        needsNavigationChanged_ = watched.Value();
    }

    Result<void> built = BuildCommands();
    toolbarTarget_ = {.view = viewport_.Get(),
                      .commands = commands_.Get(),
                      .shaper = shaper_,
                      .menus = args_.menus,
                      .viewModesMenu = LevelViewportViewModesMenuName,
                      .snapping = args_.settings != nullptr ? &snapping_ : nullptr,
                      .cameraMovementMenu = true};
    if (built) {
        built = BuildGenericCommands();
    }

    if (built) {
        built = BuildLevelCommands();
        toolbarTarget_.showCommands = levelCommands_.Get();
        toolbarTarget_.showFlags = Span<const Guid>(LevelViewportShowFlags);
    }

    if (built) {
        built = TryAddChild(viewport_);
    }

    // 글자는 장면 위, 가이드와 안내 글 아래다.
    if (built) {
        built = TryAddChild(debugTexts_.Layer());
    }

    if (built) {
        built = TryAddChild(guide_);
    }

    if (built) {
        built = TryAddChild(hint_);
    }

    if (built) {
        built = TryAddChild(lightingNoticeBox_);
    }

    if (built) {
        built = TryAddChild(navigationNoticeBox_);
    }

    if (built) {
        built = TryAddChild(legend_);
    }

    if (built) {
        built = TryAddChild(toolBarHost_);
    }

    if (built) {
        built = TryAddChild(tryoutBar_);
    }

    if (built) {
        built = TryAddChild(contextMenu_);
    }

    // 맨 앞이다. 게임 화면은 이 앞에 끼운다(ShowTryoutView).
    if (built) {
        built = TryAddChild(transition_);
    }

    if (built) {
        built = worldSource_->AddListener(*this);
        listening_ = built.IsOk();
    }

    if (built && args_.modes != nullptr) {
        built = args_.modes->AddListener(*this);
        watchingModes_ = built.IsOk();
    }

    if (built && args_.tracker != nullptr) {
        built = args_.tracker->Add(*this);
        tracked_ = built.IsOk();
        if (tracked_ && args_.keys != nullptr) {
            args_.tracker->ReceiveKeys(*args_.keys);
        }
    }

    if (!built) {
        return built;
    }

    initialized_ = true;
    ConnectView();
    ConnectGizmo();
    ConnectSelection();
    UpdateHint();
    UpdateLightingNotice();
    UpdateNavigationNotice();
    UpdateLightingView();
    if (args_.tryoutViewports != nullptr) {
        // 도는 Tryout의 화면이 자리를 기다리면 이 안에서 바로 끼운다.
        auto added = args_.tryoutViewports->Add(*this);
        slotted_ = added.IsOk();
        if (!added) {
            Log::Warning(LogLevelEditor,
                         "The level viewport could not offer itself to Tryout ({Error})",
                         ErrorCodeName(added.Error()));
        }
    }

    return Result<void>::Success();
}

Result<void>
LevelViewportPanel::ShowTryoutView(const SharedPtr<ui::Element>& view,
                                   const SharedPtr<ui::Element>& toolBarHint) noexcept {
    if (auto added = TryInsertChild(ChildCount() - 1, view); !added) {
        return added;
    }

    RestoreEditView();
    tryoutView_ = view;
    tryoutBar_->Open(toolBarHint);
    SetEditViewShown(false);
    transition_->Play(LevelViewportTransitionKind::StartingTryout);
    return Result<void>::Success();
}

void LevelViewportPanel::HideTryoutView() noexcept {
    RemoveTryoutView();
    RestoreEditView();
    SetEditViewShown(true);
    // 돌아온 모드의 브러시와 gizmo는 마우스를 움직이기 전에도 지금 자리에 보인다.
    interaction_->RefreshHover();
    transition_->Play(LevelViewportTransitionKind::ReturningToEditor);
}

void LevelViewportPanel::RemoveTryoutView() noexcept {
    if (tryoutView_) {
        (void)RemoveChild(*tryoutView_);
        tryoutView_.Reset();
    }

    tryoutBar_->Close();
}

bool LevelViewportPanel::CanEjectTryoutView() const noexcept {
    return worldView_ && worldView_->TryoutSource().IsOpen();
}

void LevelViewportPanel::EjectTryoutView(const Optional<TryoutViewPoint>& point) noexcept {
    RemoveTryoutView();
    editCamera_ = viewport_->Navigation().Camera();
    // 모드가 쥔 것은 편집 World를 보는 동안 끝낸다.
    UpdateSkippedModes();
    worldView_->Choose(EditorWorldChoice::TryoutOnly);
    if (point.HasValue()) {
        // 편집 카메라에는 Roll을 고칠 길이 없다. 직교 보기의 회전은 보기 종류가 정한다(UE
        // ToggleBetweenPIEandSIE).
        EditorViewportCamera camera = editCamera_.Value();
        camera.Transform().location = point.Value().location;
        if (camera.IsPerspective()) {
            camera.perspective.rotation = point.Value().rotation;
            camera.perspective.rotation.roll = 0.0;
        }

        ShowCamera(camera);
    }

    viewport_->SetRealtimeOverride(true);
    SetEditViewShown(true);
    transition_->Play(LevelViewportTransitionKind::EjectingPlayer);
    FocusViewport();
}

TryoutViewPoint LevelViewportPanel::EjectedViewPoint() const noexcept {
    const EditorViewportCamera& camera = viewport_->Navigation().Camera();
    TryoutViewPoint point{.location = camera.Transform().location};
    if (camera.IsPerspective()) {
        point.rotation = camera.perspective.rotation;
    }

    return point;
}

Optional<TryoutEjectedView> LevelViewportPanel::EjectedView() const noexcept {
    const EditorViewportCamera& camera = viewport_->Navigation().Camera();
    const IntVec2 size = viewport_->PixelSize();
    const auto projection = EditorViewportProjection::Make(camera, size);
    if (!projection) {
        return {};
    }

    return TryoutEjectedView{.element = viewport_.Get(),
                             .viewProjection = projection->ViewProjection(),
                             .location = projection->ViewLocation(),
                             .size = size};
}

void LevelViewportPanel::RestoreEditView() noexcept {
    if (!editCamera_.HasValue()) {
        return;
    }

    // 게임 World에서 끌던 기즈모는 그 World를 보는 동안 끝내야 기록이 닫힌다.
    viewport_->StopInput();
    worldView_->Choose(EditorWorldChoice::Editor);
    ShowCamera(editCamera_.Value());
    editCamera_.Reset();
    viewport_->SetRealtimeOverride({});
    UpdateSkippedModes();
}

void LevelViewportPanel::ShowDebugTexts() noexcept {
    const WorldDocument* const document = worldSource_->Document();
    // 글자를 만드는 것은 게임 코드다. 게임의 설정과 언어 안에서 부른다.
    EditDocumentGate* const gate = document != nullptr ? document->Gate() : nullptr;
    if (gate != nullptr && !gate->Enter()) {
        return;
    }

    debugTexts_.Show(worldSource_->GetWorld(), viewport_->Navigation().Camera(),
                     viewport_->PixelSize(), viewport_->DpiScale());
    if (gate != nullptr) {
        gate->Leave();
    }
}

void LevelViewportPanel::ShowCamera(const EditorViewportCamera& camera) noexcept {
    if (auto shown = viewport_->SetCamera(camera); !shown) {
        Log::Warning(LogLevelEditor, "The level viewport camera could not be moved ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

void LevelViewportPanel::FocusViewport() noexcept {
    ui::Application* const app = ui::Application::Find(*this);
    if (app == nullptr) {
        return;
    }

    if (auto focused = app->SetFocus(0, *viewport_); !focused) {
        Log::Warning(LogLevelEditor,
                     "The level viewport could not take focus from the game view ({Error})",
                     ErrorCodeName(focused.Error()));
    }
}

void LevelViewportPanel::AdjustTryoutView(render::ViewDesc& view) noexcept {
    tryoutBar_->Apply(view);
}

void LevelViewportPanel::SetEditViewShown(bool shown) noexcept {
    if (!shown) {
        // 끌던 카메라와 기즈모, 눌린 키는 숨는 화면에 남지 않는다.
        viewport_->StopInput();
        interaction_->OnHover({});
    }

    const ui::Visibility visibility = shown ? ui::Visibility::Visible : ui::Visibility::Collapsed;
    viewport_->SetVisibility(visibility);
    // 편집 툴바는 숨은 화면의 카메라·gizmo·보기를 바꾼다. 게임 화면에는 tryoutBar_가 선다.
    toolBarHost_->SetVisibility(visibility);
    debugTexts_.Layer()->SetVisibility(shown ? ui::Visibility::HitTestInvisible
                                             : ui::Visibility::Collapsed);
    guide_->SetVisibility(shown ? ui::Visibility::HitTestInvisible : ui::Visibility::Collapsed);
    // 돌아온 편집 화면은 그동안 바뀐 장면을 다시 그린다.
    if (shown) {
        viewport_->RequestRedraw();
        debugTexts_.Request();
    }

    InvalidateLayout();
}

void LevelViewportPanel::ConnectGizmo() noexcept {
    if (auto connected = gizmo_->Connect(); !connected) {
        // 구독 없이는 선택이 바뀌어도 gizmo가 다음 그리기까지 늦는다 — 레벨 바뀜에서 다시 한다.
        Log::Warning(LogLevelEditor,
                     "The level viewport gizmo could not watch the selection ({Error})",
                     ErrorCodeName(connected.Error()));
    }
}

void LevelViewportPanel::OnGizmoChanged() noexcept {
    if (toolBar_) {
        toolBar_->RequestRebuild();
    }
}

void LevelViewportPanel::ApplyControlSettings() noexcept {
    const void* value = args_.settings->FindSettings(GeneratedType<EditorViewportSettings>::Id());
    if (value == nullptr) {
        if (!controlSettingsMissingNoted_) {
            controlSettingsMissingNoted_ = true;
            Log::Warning(LogLevelEditor, "The level viewport control settings are not registered "
                                         "in the settings context; viewports use the defaults");
        }

        viewport_->Navigation().SetInvertMiddleMousePan(false);
        return;
    }

    const auto& controls = *static_cast<const EditorViewportSettings*>(value);
    viewport_->Navigation().SetInvertMiddleMousePan(controls.invertMiddleMousePan);
}

void LevelViewportPanel::OnSettingsSynced() noexcept {
    ApplyControlSettings();
    // Realtime이 꺼져도 켜고 끈 navmesh와 바꾼 기즈모 크기가 바로 보인다(메뉴, 단축키, 콘솔 어디서
    // 바꿔도 같다).
    const bool isResized = shownGizmoScale_ != snapping_.GizmoScale();
    shownGizmoScale_ = snapping_.GizmoScale();
    if (navigationDisplay_.HasChanged() || isResized) {
        viewport_->RequestRedraw();
    }
}

void LevelViewportPanel::ApplySavedSettings() noexcept {
    const Optional<LevelViewportInstanceSettings> saved =
        args_.preferences != nullptr ? args_.preferences->Viewport(LevelViewportDefaultKey)
                                     : Optional<LevelViewportInstanceSettings>();
    if (!saved.HasValue()) {
        viewport_->SetRealtime(viewport_->Navigation().Camera().IsPerspective() &&
                               !platform::IsRemoteSession());
        return;
    }

    viewport_->SetRealtime(saved.Value().realtime);
    viewport_->SetVolumeLightmapSamplesVisible(saved.Value().volumeLightmapSamples);
    viewport_->SetVirtualTexturePrimitivesVisible(saved.Value().virtualTexturePrimitives);
    const EditorViewportExposure exposure{.fixed = saved.Value().fixedExposure,
                                          .ev100 = saved.Value().fixedEv100};
    if (!viewport_->SetExposure(exposure)) {
        Log::Warning(LogLevelEditor,
                     "The saved viewport exposure {Ev100} is outside [{Min}, {Max}]; the viewport "
                     "uses the game settings",
                     exposure.ev100, EditorViewportMinFixedEv100, EditorViewportMaxFixedEv100);
    }
}

Text LevelViewportPanel::HintText() const noexcept {
    return hintShown_ != nullptr ? Text(*hintShown_) : Text();
}

void LevelViewportPanel::FrameSelection() noexcept {
    if (const WorldDocument* document = worldSource_->Document(); document != nullptr) {
        FrameObjects(document->Selection().Elements());
    }
}

void LevelViewportPanel::FrameObjects(Span<const ObjectHandle> objects) noexcept {
    World* world = worldSource_->GetWorld();
    if (world == nullptr) {
        return;
    }

    auto box = LevelSelectionFocusBox(*world, objects, allocator_);
    if (!box) {
        Log::Warning(LogLevelEditor,
                     "The bounds of the objects to frame could not be read ({Error})",
                     ErrorCodeName(box.Error()));
        return;
    }

    // 맞출 것이 없으면 아무 일도 하지 않는다(UE MoveViewportCamerasToActor 빈 상자).
    if (!box.Value().HasValue()) {
        return;
    }

    const Box<double>& bounds = box.Value().Value();
    if (auto framed = viewport_->FrameBox(bounds.Center(), bounds.HalfExtents()); !framed) {
        Log::Warning(LogLevelEditor, "The viewport could not frame the objects ({Error})",
                     ErrorCodeName(framed.Error()));
    }
}

bool LevelViewportPanel::CanFrameSelection() const noexcept {
    const WorldDocument* document = worldSource_->Document();
    return worldSource_->IsOpen() && document != nullptr && document->Selection().Count() > 0;
}

Vec2 LevelViewportPanel::ComputeDesiredSize(float) const noexcept {
    // 독 칸이 크기를 정한다(viewport는 바라는 크기가 없다 — UE SViewport 기본).
    const ui::Element* bar =
        tryoutView_ ? static_cast<const ui::Element*>(tryoutBar_.Get()) : toolBarHost_.Get();
    return bar != nullptr ? Vec2{0.0f, bar->GetDesiredSize().y} : Vec2{};
}

Result<void> LevelViewportPanel::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!initialized_) {
        return Result<void>::Success();
    }

    // 툴바는 창에 붙은 뒤 짓는다(Application이 다시 짓기 타이머를 쥔다). 패널이 다른 창으로 옮겨
    // 가면(독 창 사이) 옛 창 툴바를 놓고 이 창에서 다시 짓는다.
    if (toolBar_) {
        const ui::Application* app = ui::Application::Find(*this);
        if (app != nullptr && !toolBar_->IsBuiltFor(*app)) {
            toolBar_.Reset();
            toolBarTried_ = false;
        }
    }

    if (!toolBarTried_) {
        BuildToolBar();
        // 새 툴바는 이번 측정이 끝난 뒤 붙었다 — 배치 전에 패널이 자식에게 주는 배율로 잰다(재지
        // 않은 툴바는 배율 0으로 숨은 항목을 재다 InvalidArgument로 프레임을 멈춘다).
        if (auto measured = toolBarHost_->Prepass(MeasuredLayoutScale() * RelativeLayoutScale());
            !measured) {
            return measured;
        }
    }

    // 창에 붙기 전에는 타이머를 걸 수 없다. 창을 옮기면 새 창의 것으로 건다.
    UpdateModeTimer();
    // 장면 연결은 서비스가 정한다(ST9b4) — 배치마다 안내 글을 맞춘다.
    UpdateHint();
    const float width = geometry.size.x;
    ui::Element& row = tryoutView_ ? static_cast<ui::Element&>(*tryoutBar_) : *toolBarHost_;
    const bool barShown = row.GetVisibility() != ui::Visibility::Collapsed;
    const float barHeight = barShown ? row.GetDesiredSize().y : 0.0f;
    const float bar = barHeight < geometry.size.y ? barHeight : geometry.size.y;
    const float below = geometry.size.y - bar;
    // 세로 상자다(UE SEditorViewport 새 툴바 — 툴바 줄 + viewport 칸).
    Result<void> arranged = Result<void>::Success();
    if (barShown) {
        arranged = row.ArrangeIfNeeded(
            geometry.MakeChild({width, bar}, LevelViewportOffset(0, 0), {}, {}));
    }

    if (arranged && transition_->GetVisibility() != ui::Visibility::Collapsed) {
        arranged = transition_->ArrangeIfNeeded(
            geometry.MakeChild({width, below}, LevelViewportOffset(0, bar), {}, {}));
    }

    // 메뉴 자리는 원점에 크기 0이다(지점은 OpenAt이 준다).
    if (arranged) {
        arranged = contextMenu_->ArrangeIfNeeded(
            geometry.MakeChild({}, LevelViewportOffset(0, 0), {}, {}));
    }

    if (arranged && tryoutView_) {
        // 게임 화면이 편집 화면 자리를 다 채운다(안내 글·알림은 그 아래에 가려진다).
        return tryoutView_->ArrangeIfNeeded(
            geometry.MakeChild({width, below}, LevelViewportOffset(0, bar), {}, {}));
    }

    if (arranged) {
        arranged = viewport_->ArrangeIfNeeded(
            geometry.MakeChild({width, below}, LevelViewportOffset(0, bar), {}, {}));
    }

    if (arranged) {
        // viewport가 새 크기와 배율을 안 뒤에 놓는다.
        if (debugTexts_.IsRequested()) {
            ShowDebugTexts();
        }

        arranged = debugTexts_.Layer()->ArrangeIfNeeded(
            geometry.MakeChild({width, below}, LevelViewportOffset(0, bar), {}, {}));
    }

    if (arranged) {
        arranged = guide_->ArrangeIfNeeded(
            geometry.MakeChild({width, below}, LevelViewportOffset(0, bar), {}, {}));
    }

    if (arranged && hint_->GetVisibility() != ui::Visibility::Collapsed) {
        const Vec2 size = hint_->GetDesiredSize();
        arranged = hint_->ArrangeIfNeeded(geometry.MakeChild(
            size, LevelViewportOffset((width - size.x) * 0.5f, bar + (below - size.y) * 0.5f), {},
            {}));
    }

    float noticeTop = bar + LevelViewportNoticeMargin;
    if (arranged && lightingNoticeBox_->GetVisibility() != ui::Visibility::Collapsed) {
        const Vec2 size = lightingNoticeBox_->GetDesiredSize();
        arranged = lightingNoticeBox_->ArrangeIfNeeded(geometry.MakeChild(
            size, LevelViewportOffset(LevelViewportNoticeMargin, noticeTop), {}, {}));
        noticeTop += size.y + LevelViewportNoticeMargin;
    }

    if (arranged && navigationNoticeBox_->GetVisibility() != ui::Visibility::Collapsed) {
        const Vec2 size = navigationNoticeBox_->GetDesiredSize();
        arranged = navigationNoticeBox_->ArrangeIfNeeded(geometry.MakeChild(
            size, LevelViewportOffset(LevelViewportNoticeMargin, noticeTop), {}, {}));
        noticeTop += size.y + LevelViewportNoticeMargin;
    }

    if (arranged && legend_->GetVisibility() != ui::Visibility::Collapsed) {
        arranged = legend_->ArrangeIfNeeded(
            geometry.MakeChild(legend_->GetDesiredSize(),
                               LevelViewportOffset(LevelViewportNoticeMargin, noticeTop), {}, {}));
    }

    return arranged;
}

ui::KeyReply LevelViewportPanel::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    // viewport 요소가 먼저 받는다(비행 키). 받지 않은 키가 목록으로 간다(UE SEditorViewport
    // OnKeyDown ProcessCommandBindings — Outliner와 같은 꼴, Tryout 키는 창 목록에 양보한다).
    // gizmo를 끄는 동안의 편집은 그 기록 안에 들어가 놓을 때 함께 되돌려질 수 있어 받지 않는다.
    const bool draggingGizmo = gizmo_ && gizmo_->IsDragging();
    // 게임 화면이 보이는 동안에는 숨은 편집 화면의 명령을 듣지 않는다.
    if (!tryoutView_ && key.input.type == input::InputEventType::KeyDown &&
        !YieldsToTryout(key.chord) &&
        ((commands_ && commands_->Process(key.chord, key.input.repeat)) ||
         (!draggingGizmo &&
          ((genericCommands_ && genericCommands_->Process(key.chord, key.input.repeat)) ||
           (levelCommands_ && levelCommands_->Process(key.chord, key.input.repeat)))) ||
         ProcessModeKey(key.chord, key.input.repeat))) {
        return ui::KeyReply::Handled();
    }

    return Element::OnKeyEvent(key);
}

bool LevelViewportPanel::ProcessForwardedKey(const ui::KeyChord& chord, bool repeat) noexcept {
    // 게임 화면이 보이는 동안 숨은 편집 화면을 바꾸지 않는다(OnKeyEvent와 같다).
    return !tryoutView_ && !YieldsToTryout(chord) &&
           ((forwardedCommands_ && forwardedCommands_->Process(chord, repeat)) ||
            ProcessModeKey(chord, repeat));
}

bool LevelViewportPanel::ProcessModeKey(const ui::KeyChord& chord, bool repeat) const noexcept {
    return args_.modeCommands != nullptr && args_.modeCommands->Process(chord, repeat);
}

ui::PointerReply LevelViewportPanel::OnPreviewPointerDown(const ui::PointerEvent& event) noexcept {
    if (tracked_) {
        args_.tracker->SetCurrent(*this);
    }

    if (slotted_) {
        args_.tryoutViewports->SetCurrent(*this);
    }

    return Element::OnPreviewPointerDown(event);
}

ui::DragOverReply LevelViewportPanel::OnDragOver(const ui::DragEvent& event) noexcept {
    auto* drag = ui::DragOperationCast<AssetDragOperation>(event.operation.Get());
    if (drag == nullptr) {
        return ui::DragOverReply::Unhandled;
    }

    const Optional<IntVec2> pixel = viewport_->PixelAt(event.pointer.position);
    if (!pixel.HasValue()) {
        // 툴바 줄로 나왔다 — viewport에서 보인 판정을 지운다.
        drag->SetVerdict(ui::DragOverReply::Unhandled);
        EndDropPreview();
        return ui::DragOverReply::Unhandled;
    }

    const ui::DragOverReply reply = assetDrop_.Judge(*drag);
    if (reply == ui::DragOverReply::Accept && DrawsScene()) {
        dropPreview_.Follow(*drag, pixel.Value());
        viewport_->RequestRedraw();
    } else {
        EndDropPreview();
    }

    return reply;
}

void LevelViewportPanel::OnDragLeave(const ui::DragEvent& event) noexcept {
    if (auto* drag = ui::DragOperationCast<AssetDragOperation>(event.operation.Get())) {
        drag->SetVerdict(ui::DragOverReply::Unhandled);
        // 놓은 뒤에도 불린다. 그때는 놓기가 끝날 때 지운다.
        if (!dropPreview_.IsHeld()) {
            EndDropPreview();
        }
    }
}

void LevelViewportPanel::EndDropPreview() noexcept {
    const bool shown = !dropPreview_.Entities().IsEmpty();
    dropPreview_.End();
    if (shown && viewport_) {
        viewport_->RequestRedraw();
    }
}

void LevelViewportPanel::SettleDropPreview() noexcept {
    if (dropPreview_.IsHeld() && !assetDrop_.HasPending()) {
        EndDropPreview();
    }
}

bool LevelViewportPanel::OnDrop(const ui::DragEvent& event) noexcept {
    auto* drag = ui::DragOperationCast<AssetDragOperation>(event.operation.Get());
    const Optional<IntVec2> pixel = viewport_->PixelAt(event.pointer.position);
    if (drag == nullptr || !pixel.HasValue() || !assetDrop_.Drop(*drag, pixel.Value())) {
        return false;
    }

    // 놓은 Actor가 나타날 때까지 미리보기를 세워 둔다.
    dropPreview_.Hold();
    if (DrawsScene()) {
        // Realtime이 꺼져도 다음 장면 프레임이 요청을 싣는다.
        viewport_->RequestRedraw();
    } else {
        assetDrop_.PlaceWithoutScene(viewport_->Navigation().Camera(), viewport_->PixelSize());
    }

    SettleDropPreview();

    if (tracked_) {
        args_.tracker->SetCurrent(*this);
    }

    // 놓은 Actor에 바로 키(Delete·F 등)를 쓸 수 있게 한다.
    if (ui::Application* app = ui::Application::Find(*this)) {
        if (auto focused = app->SetFocus(event.pointer.userId, *viewport_); !focused) {
            Log::Warning(LogLevelEditor,
                         "The level viewport could not take focus after a drop ({Error})",
                         ErrorCodeName(focused.Error()));
        }
    }

    return true;
}

bool LevelViewportPanel::DrawsScene() const noexcept {
    return registration_.IsActive() &&
           (args_.scenes == nullptr || args_.scenes->IsSceneConnected());
}

void LevelViewportPanel::OnWorldReleasing(EditorWorldSource&) noexcept {
    // 앞 World가 살아 있을 때 거기 둔 것(미리보기 Actor·외곽선 표시·구독·시점)을 거둔다.
    if (World* world = worldSource_->GetWorld(); world != nullptr) {
        ForgetEditorViewportView(*world);
    }

    // 앞 World에 대한 물음이다.
    deletion_.Close();
    assetDrop_.Clear();
    dropPreview_.End();
    gizmo_->Release();
    outline_.Unbind();
    picking_.Bind(nullptr, nullptr, nullptr);
}

void LevelViewportPanel::OnWorldChanged(EditorWorldSource&) noexcept {
    // 새 World로 다시 건다(STD200 — 등록부는 앞 World를 역참조하지 않는다).
    ConnectView();
    ConnectGizmo();
    ConnectSelection();
    UpdateHint();
    if (toolBar_) {
        // Frame Selected 켜짐이 바뀐다.
        toolBar_->RequestRebuild();
    }
}

bool LevelViewportPanel::FillSceneView(render::ViewDesc& view, render::ViewId id) noexcept {
    // 숨은 편집 화면은 그리지 않는다.
    return !tryoutView_ && viewport_->FillView(view, id, true);
}

void LevelViewportPanel::OnSceneViewDrawn() noexcept {
    picking_.NoteDrawn();
    assetDrop_.NoteDrawn();
    dropPreview_.NoteDrawn();
    viewport_->NotifySceneFrame();
    // 이번 World 프레임이 낸 글자는 다음 창 배치에서 보인다.
    debugTexts_.Request();
    // 결과를 기다리는 동안 프레임을 이어 돌린다(결과 통지는 다음 장면 프레임이 거둔다 — Realtime이
    // 꺼져도 결과 도착으로 끝난다, 42.9절 3).
    if (picking_.HasPending() || assetDrop_.HasPending() || dropPreview_.HasPending()) {
        viewport_->RequestRedraw();
    }
}

void LevelViewportPanel::OnWorldFrameStarting() noexcept {
    World* const world = worldSource_->GetWorld();
    debugTexts_.NoteShown(world);
    if (world == nullptr) {
        return;
    }

    if (SharesViewWith(*world)) {
        ShareEditorViewportView(*world, viewport_->Navigation().Camera(), viewport_->PixelSize());
    }

    // 이번 World 프레임이 표시를 바꿀 수 있다(EngineRuntime 16장 ERD250). Realtime이 꺼져 있어도
    // 그린다.
    if (world->SubsystemsWantEditorFrame()) {
        viewport_->RequestRedraw();
    }
}

bool LevelViewportPanel::SharesViewWith(const World& world) const noexcept {
    const LevelViewportPanel* current =
        args_.tracker != nullptr ? args_.tracker->Current() : nullptr;
    return current == nullptr || current == this || current->worldSource_->GetWorld() != &world;
}

void LevelViewportPanel::OnSceneChanged() noexcept {
    viewport_->RequestRedraw();
}

Result<void> LevelViewportPanel::DrawSceneViewElements(const render::ViewDesc&,
                                                       SceneViewElements& out) noexcept {
    // 바닥 격자다(37.14절 2 — 채운 view와 같은 카메라·크기로 짓는다).
    if (viewport_->IsGridVisible()) {
        if (auto grid = AppendEditorViewportGrid(viewport_->Navigation().Camera(),
                                                 viewport_->PixelSize(), out);
            !grid) {
            return grid;
        }
    }

    DrawMode(out);
    if (UsesSockets()) {
        if (auto sockets = AppendLevelSockets(allocator_, *worldSource_->GetWorld(), out);
            !sockets) {
            return sockets;
        }
    }

    // 변환 gizmo는 격자와 모드의 표시 위다(42.8절 3 — Foreground).
    return gizmo_->Append(out);
}

EditorMode* LevelViewportPanel::ShownMode() const noexcept {
    return args_.modes != nullptr && !IsEjected() ? args_.modes->Active() : nullptr;
}

void LevelViewportPanel::UpdateSkippedModes() noexcept {
    const bool skips = IsEjected();
    interaction_->SkipModes(skips);
    gizmo_->SkipModes(skips);
}

void LevelViewportPanel::DrawMode(SceneViewElements& out) noexcept {
    EditorMode* mode = ShownMode();
    if (mode == nullptr) {
        return;
    }

    const auto drawn = mode->AppendElements(*viewport_, out);
    if (!drawn && !modeDrawFailed_) {
        Log::Error(LogLevelEditor, "Editor mode {Mode} could not draw in the viewport ({Error})",
                   args_.modes->ActiveId(), ErrorCodeName(drawn.Error()));
    }

    modeDrawFailed_ = !drawn;
}

bool LevelViewportPanel::IsDraggingGizmo() const noexcept {
    return gizmo_ && gizmo_->IsDragging();
}

void LevelViewportPanel::OnActiveModeLeaving(EditorModeManager&, EditorMode* mode) noexcept {
    modeTimer_.Reset();
    interaction_->EndMode(mode);
}

void LevelViewportPanel::OnActiveModeChanged(EditorModeManager&, StringView) noexcept {
    modeDrawFailed_ = false;
    picking_.ForgetMode();
    gizmo_->ForgetTakenMode();
    // 새 모드의 브러시와 gizmo는 마우스를 움직이기 전에도 지금 자리에 보인다.
    interaction_->RefreshHover();
    viewport_->RequestRedraw();
    UpdateModeTimer();
}

void LevelViewportPanel::OnUpdateRequested(EditorModeManager&) noexcept {
    interaction_->DropBlockedDrag();
    viewport_->RequestRedraw();
    UpdateModeTimer();
}

void LevelViewportPanel::OnGizmoModeTaken(EditorModeManager&,
                                          const Optional<EditorViewportGizmoMode>& mode) noexcept {
    if (mode) {
        gizmo_->TakeMode(*mode);
    } else {
        gizmo_->ReturnMode();
    }
}

void LevelViewportPanel::OnCurrentViewportChanged() noexcept {
    UpdateModeTimer();
}

bool LevelViewportPanel::TicksMode() const noexcept {
    const EditorMode* mode = args_.modes != nullptr ? args_.modes->Active() : nullptr;
    const bool isCurrent = args_.tracker == nullptr || args_.tracker->Current() == this;
    return mode != nullptr && isCurrent && mode->NeedsTick();
}

void LevelViewportPanel::UpdateModeTimer() noexcept {
    // 조종을 놓은 동안에도 돌린다. 모드는 파일 쓰기처럼 시작한 일을 Tick에서 끝낸다.
    ui::Application* app = ui::Application::Find(*this);
    if (app == nullptr || (!TicksMode() && !gizmo_->HasFadingSnapPoints())) {
        modeTimer_.Reset();
        return;
    }

    if (modeTimer_ && modeTimerApp_ == app) {
        return;
    }

    auto timer = app->StartFrameTimer(viewport_,
                                      Delegate<void(double)>::CreateLambda(
                                          [this](double seconds) noexcept { TickMode(seconds); }));
    if (!timer) {
        // 입력과 배치마다 다시 하므로 한 번만 남긴다.
        if (!modeTimerFailed_) {
            Log::Error(LogLevelEditor,
                       "The editor mode frame timer could not start ({Error}); the mode does not "
                       "update every frame",
                       ErrorCodeName(timer.Error()));
        }

        modeTimerFailed_ = true;
        return;
    }

    modeTimerFailed_ = false;
    modeTimer_ = Move(timer.Value());
    modeTimerApp_ = app;
}

void LevelViewportPanel::TickMode(double seconds) noexcept {
    if (gizmo_->HasFadingSnapPoints()) {
        gizmo_->AdvanceSnapPoints(seconds);
    }

    if (TicksMode()) {
        EditorModeCall call(*args_.modes);
        if (EditorMode* mode = call.Mode(); mode != nullptr && mode->NeedsTick()) {
            mode->Tick(*viewport_, seconds);
        }
    }

    // 콜백 안에서 자기 타이머를 놓아도 된다.
    UpdateModeTimer();
}

Result<void>
LevelViewportPanel::CollectEditorPicks(const render::ViewDesc&,
                                       Array<render::EditorPickRequest>& out) noexcept {
    auto collected = picking_.Collect(out);
    if (collected) {
        collected =
            assetDrop_.Collect(viewport_->Navigation().Camera(), viewport_->PixelSize(), out);
    }

    if (collected) {
        collected =
            dropPreview_.Collect(viewport_->Navigation().Camera(), viewport_->PixelSize(), out);
    }

    if (!collected) {
        // 등록부가 이 view의 요청을 모두 뺀다. 셋 다 다음 프레임에 다시 싣는다.
        picking_.ReleaseLoaded();
        assetDrop_.ReleaseLoaded();
        dropPreview_.ReleaseLoaded();
    }

    return collected;
}

void LevelViewportPanel::OnEditorPickResult(const render::EditorPickResult& result) noexcept {
    if (assetDrop_.ApplyResult(result)) {
        SettleDropPreview();
    } else if (dropPreview_.ApplyResult(result)) {
        // Realtime이 꺼져도 만들거나 옮긴 미리보기를 그린다.
        viewport_->RequestRedraw();
    } else {
        picking_.ApplyResult(result);
    }
}

void LevelViewportPanel::OnEditorPickResultLost() noexcept {
    picking_.DropSent();
    assetDrop_.OnResultLost();
    dropPreview_.OnResultLost();
    SettleDropPreview();
}

bool LevelViewportPanel::UsesSockets() const noexcept {
    if (args_.tracker == nullptr || !args_.tracker->IsSocketSnapping()) {
        return false;
    }

    const EditorMode* mode = ShownMode();
    return (mode == nullptr || mode->UsesTransformGizmo()) &&
           MakeOutlinerLevelTarget(allocator_, *worldSource_).AllowsStructure();
}

bool LevelViewportPanel::AttachToClickedSocket(const EditorViewportClick& click) noexcept {
    if (click.button != EditorViewportButton::Left || !UsesSockets()) {
        return false;
    }

    const Optional<EditorViewportProjection> projection =
        EditorViewportProjection::Make(viewport_->Navigation().Camera(), viewport_->PixelSize());
    if (!projection) {
        return false;
    }

    auto socket =
        FindLevelSocket(allocator_, *worldSource_->GetWorld(), *projection, click.pointer.pixel,
                        LevelViewportSocketReach * click.pointer.dpiScale);
    if (!socket) {
        Log::Warning(LogLevelEditor, "The clicked socket could not be looked up ({Error})",
                     ErrorCodeName(socket.Error()));
        return false;
    }

    if (!socket.Value()) {
        return false;
    }

    const CommandResult attached = AttachSelectionToSocket(
        MakeOutlinerLevelTarget(allocator_, *worldSource_), *socket.Value(), args_.notifications);
    if (!attached.IsSuccess()) {
        Log::Warning(LogLevelEditor,
                     "The selection could not be attached to the socket ({Status}, {Issue}, "
                     "{Error})",
                     CommandStatusName(attached.status), CommandIssueName(attached.issue),
                     ErrorCodeName(attached.error));
    }

    viewport_->RequestRedraw();
    return true;
}

void LevelViewportPanel::RequestClickPick(const EditorViewportClick& click) noexcept {
    // 열린 레벨이 없으면 고를 것이 없다(안내 글만 보인다).
    if (!worldSource_->IsOpen() || AttachToClickedSocket(click)) {
        return;
    }

    if (auto requested = picking_.RequestClick(click, viewport_->PixelSize()); !requested) {
        Log::Warning(LogLevelEditor, "The viewport click could not be picked ({Error})",
                     ErrorCodeName(requested.Error()));
        return;
    }

    // Realtime이 꺼져도 다음 장면 프레임이 요청을 싣는다(42.9절 3).
    viewport_->RequestRedraw();
}

void LevelViewportPanel::RequestMarqueePick(const EditorViewportMarquee& marquee) noexcept {
    if (!worldSource_->IsOpen()) {
        return;
    }

    if (auto requested = picking_.RequestMarquee(marquee); !requested) {
        Log::Warning(LogLevelEditor, "The viewport marquee could not be picked ({Error})",
                     ErrorCodeName(requested.Error()));
        return;
    }

    viewport_->RequestRedraw();
}

void LevelViewportPanel::ConnectSelection() noexcept {
    World* world = worldSource_->GetWorld();
    WorldDocument* document = worldSource_->Document();
    picking_.Bind(world, document, document != nullptr ? &worldSource_->Commands() : nullptr);
    if (auto bound = outline_.Bind(world, document); !bound) {
        // 구독 없이는 외곽선이 선택을 따라가지 않는다 — 레벨 바뀜에서 다시 한다.
        Log::Warning(LogLevelEditor,
                     "The level viewport selection outline could not watch the selection ({Error})",
                     ErrorCodeName(bound.Error()));
    }
}

void LevelViewportPanel::OnFrameRequested(EditorWorldSource&,
                                          Span<const ObjectHandle> objects) noexcept {
    FrameObjects(objects);
}

void LevelViewportPanel::OnWorldAdvanced(EditorWorldSource&, bool structureChanged) noexcept {
    // 게임이 바꾼 것은 문서 revision을 올리지 않는다. Mobility나 루트가 아닌 컴포넌트의 부모는
    // 알림도 없이 바뀐다.
    gizmo_->OnWorldAdvanced();
    if (structureChanged) {
        outline_.Sync();
    }
}

Result<void> LevelViewportPanel::BuildGenericCommands() noexcept {
    const ui::CommandSet* generic =
        args_.commands != nullptr ? args_.commands->FindSet(GenericCommandSetName) : nullptr;
    if (generic == nullptr) {
        Log::Warning(LogLevelEditor,
                     "The level viewport has no Generic command set; Delete, Select All, Undo and "
                     "Redo are unavailable");
        return Result<void>::Success();
    }

    auto list = SharedPtr<ui::CommandList>::TryMake(allocator_, allocator_, *generic,
                                                    args_.commands->Bindings());
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    LevelViewportPanel* self = this;
    edits_.Initialize(
        {.owner = this,
         .modes = args_.modes,
         .tryout = args_.tryout,
         .isDraggingGizmo = Delegate<bool()>::CreateLambda([self]() noexcept {
             return self->IsDraggingGizmo() ||
                    (self->args_.tracker != nullptr && self->args_.tracker->IsDraggingGizmo());
         }),
         .canDelete = Delegate<bool()>::CreateLambda([self]() noexcept {
             return CanDeleteLevelSelection(self->allocator_, *self->worldSource_,
                                            self->args_.tryout);
         }),
         .deleteSelection = Delegate<void()>::CreateLambda([self]() noexcept {
             self->deletion_.Run(
                 {.source = *self->worldSource_, .from = *self, .shaper = self->shaper_});
         }),
         .canDuplicate = Delegate<bool()>::CreateLambda([self]() noexcept {
             return CanDuplicateLevelSelection(self->allocator_, *self->worldSource_,
                                               self->args_.tryout);
         }),
         .duplicateSelection = Delegate<void()>::CreateLambda([self]() noexcept {
             DuplicateLevelSelection(self->allocator_, *self->worldSource_, self->args_.tracker,
                                     self->args_.notifications);
         })});
    auto mapped = edits_.Map(*list.Value(), *generic);
    if (mapped) {
        mapped = MapLevelSelectAllCommand(*list.Value(), allocator_, *worldSource_);
    }

    // 창의 Undo는 Outliner가 보는 World로 간다. 이 화면이 다른 World를 보일 수 있다(54.5절 10).
    if (mapped) {
        mapped = MapLevelHistoryCommands(*list.Value(), *worldSource_);
    }

    if (mapped) {
        genericCommands_ = Move(list.Value());
    }

    return mapped;
}

Result<void> LevelViewportPanel::BuildLevelCommands() noexcept {
    const ui::CommandSet* level =
        args_.commands != nullptr ? args_.commands->FindSet(LevelEditorCommandSetName) : nullptr;
    if (level == nullptr) {
        Log::Warning(LogLevelEditor, "The level viewport has no level editor command set; the "
                                     "selection and visibility shortcuts are unavailable");
        return Result<void>::Success();
    }

    auto list = SharedPtr<ui::CommandList>::TryMake(allocator_, allocator_, *level,
                                                    args_.commands->Bindings());
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    if (auto mapped = MapLevelCommands(*list.Value(), allocator_, *worldSource_); !mapped) {
        return mapped;
    }

    // 조종을 놓은 화면에서 바뀐 값을 가져온다(54.7절).
    if (auto mapped = MapKeepSimulationCommand(*list.Value(), allocator_, *worldSource_, session_,
                                               args_.notifications);
        !mapped) {
        return mapped;
    }

    // 표시는 viewport의 것이라 Outliner와 나누지 않는다(37.19절).
    LevelViewportPanel* self = this;
    if (auto mapped =
            list.Value()->Map(LevelEditorToggleNavigationCommand,
                              {.execute = Delegate<void()>::CreateLambda(
                                   [self]() noexcept { self->navigationDisplay_.Toggle(); }),
                               .canExecute = Delegate<bool()>::CreateLambda([self]() noexcept {
                                   return self->navigationDisplay_.IsAvailable();
                               }),
                               .isChecked = Delegate<bool()>::CreateLambda([self]() noexcept {
                                   return self->navigationDisplay_.IsShown();
                               })});
        !mapped) {
        return mapped;
    }

    if (auto mapped = MapMenuCommands(*list.Value()); !mapped) {
        return mapped;
    }

    levelCommands_ = Move(list.Value());
    actorMenu_.SetCommands(genericCommands_.Get(), levelCommands_.Get());
    return Result<void>::Success();
}

Result<void> LevelViewportPanel::BuildCommands() noexcept {
    const ui::CommandSet* set =
        args_.commands != nullptr ? args_.commands->FindSet(EditorViewportCommandSetName) : nullptr;
    if (set == nullptr) {
        // 목록 없이 간다 — 보기 종류·보기 모드 키와 툴바 명령 항목이 빠진다.
        Log::Warning(LogLevelEditor,
                     "The level viewport has no {Set} command set; its shortcuts and tool bar "
                     "commands are unavailable",
                     EditorViewportCommandSetName);
        return Result<void>::Success();
    }

    auto list = SharedPtr<ui::CommandList>::TryMake(allocator_, allocator_, *set,
                                                    args_.commands->Bindings());
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    LevelViewportPanel* self = this;
    // 보기 명령은 에셋 미리보기와 같다(48.4절 4).
    Result<void> mapped = MapEditorViewportViewCommands(*list.Value(), *viewport_);
    if (mapped) {
        mapped = MapEditorViewportLevelCommands(*list.Value(), *viewport_);
    }

    if (mapped && args_.settings != nullptr) {
        mapped = MapEditorViewportSnapCommands(*list.Value(), snapping_);
        if (mapped) {
            mapped = MapEditorViewportLevelSnapCommands(*list.Value(), snapping_);
        }

        if (LevelViewportTracker* tracker = args_.tracker; mapped && tracker != nullptr) {
            mapped = list.Value()->Map(
                EditorViewportSocketSnappingCommand,
                {.execute = Delegate<void()>::CreateLambda([tracker]() noexcept {
                     tracker->SetSocketSnapping(!tracker->IsSocketSnapping());
                 }),
                 .isChecked = Delegate<bool()>::CreateLambda(
                     [tracker]() noexcept { return tracker->IsSocketSnapping(); })});
        }
    }

    if (mapped) {
        // 레벨 viewport의 Show 메뉴에는 Navigation이 더 있다(37.19절). 처음 값은 꺼짐이다.
        list.Value()->Unmap(EditorViewportUseDefaultShowFlagsCommand);
        mapped = list.Value()->Map(EditorViewportUseDefaultShowFlagsCommand,
                                   {.execute = Delegate<void()>::CreateLambda([self]() noexcept {
                                        self->viewport_->UseDefaultShowFlags();
                                        if (self->navigationDisplay_.IsAvailable()) {
                                            self->navigationDisplay_.SetShown(false);
                                        }
                                    })});
    }

    if (mapped) {
        mapped = list.Value()->Map(EditorViewportFrameSelectedCommand,
                                   {.execute = Delegate<void()>::CreateLambda(
                                        [self]() noexcept { self->FrameSelection(); }),
                                    .canExecute = Delegate<bool()>::CreateLambda(
                                        [self]() noexcept { return self->CanFrameSelection(); })});
    }

    // gizmo 모드·좌표계다(42.8절 5 — UE SelectMode·TranslateMode·RotateMode·ScaleMode·Cycle 명령).
    for (const EditorViewportGizmoModeCommand& command : EditorViewportGizmoModeCommands) {
        if (!mapped) {
            break;
        }

        const EditorViewportGizmoMode mode = command.mode;
        mapped = list.Value()->Map(
            command.id, {.execute = Delegate<void()>::CreateLambda([self, mode]() noexcept {
                             self->gizmo_->SetMode(mode);
                             self->OnGizmoChanged();
                         }),
                         .isChecked = Delegate<bool()>::CreateLambda(
                             [self, mode]() noexcept { return self->gizmo_->Mode() == mode; })});
    }

    if (mapped) {
        mapped = list.Value()->Map(EditorViewportCycleGizmoModeCommand,
                                   {.execute = Delegate<void()>::CreateLambda([self]() noexcept {
                                        self->gizmo_->CycleMode();
                                        self->OnGizmoChanged();
                                    })});
    }

    for (const EditorViewportGizmoSpaceCommand& command : EditorViewportGizmoSpaceCommands) {
        if (!mapped) {
            break;
        }

        const EditorViewportGizmoSpace space = command.space;
        mapped = list.Value()->Map(
            command.id, {.execute = Delegate<void()>::CreateLambda([self, space]() noexcept {
                             self->gizmo_->SetSpace(space);
                             self->OnGizmoChanged();
                         }),
                         .isChecked = Delegate<bool()>::CreateLambda(
                             [self, space]() noexcept { return self->gizmo_->Space() == space; })});
    }

    if (mapped) {
        mapped = list.Value()->Map(EditorViewportCycleCoordinateSystemCommand,
                                   {.execute = Delegate<void()>::CreateLambda([self]() noexcept {
                                        self->gizmo_->CycleSpace();
                                        self->OnGizmoChanged();
                                    })});
    }

    if (!mapped) {
        return mapped;
    }

    // 넘겨 받는 키의 목록이다(37.17절 2). 동작은 패널 목록에 묻는다 — 켜짐·실행이 한 곳이다.
    auto forwarded = SharedPtr<ui::CommandList>::TryMake(allocator_, allocator_, *set,
                                                         args_.commands->Bindings());
    if (!forwarded) {
        return Result<void>::Failure(forwarded.Error());
    }

    const ui::CommandList* panelList = list.Value().Get();
    for (const Guid id : LevelViewportForwardedCommands) {
        mapped = forwarded.Value()->Map(
            id, {.execute = Delegate<void()>::CreateLambda(
                     [panelList, id]() noexcept { (void)panelList->Execute(id); }),
                 .canExecute = Delegate<bool()>::CreateLambda(
                     [panelList, id]() noexcept { return panelList->IsEnabled(id); })});
        if (!mapped) {
            return mapped;
        }
    }

    commands_ = Move(list.Value());
    forwardedCommands_ = Move(forwarded.Value());
    if (args_.settings != nullptr) {
        interaction_->SetSnapKeys(snapKeys_, *commands_);
    }

    return Result<void>::Success();
}

void LevelViewportPanel::BuildToolBar() noexcept {
    ui::Application* app = ui::Application::Find(*this);
    if (app == nullptr) {
        // 아직 창에 붙지 않았다 — 다음 배치가 다시 한다.
        return;
    }

    toolBarTried_ = true;
    if (args_.menus == nullptr) {
        Log::Warning(LogLevelEditor, "The level viewport has no menu registry; it has no tool bar");
        return;
    }

    auto toolBar =
        UniquePtr<ShellMenuToolBar>::TryMake(allocator_, allocator_, *args_.menus, shaper_, true);
    if (!toolBar) {
        Log::Warning(LogLevelEditor, "The level viewport tool bar could not be made ({Error})",
                     ErrorCodeName(toolBar.Error()));
        return;
    }

    Result<void> built = toolBar.Value()->SetStyleName(ui::ViewportToolBarStyleName);
    if (built) {
        built = toolBar.Value()->AddMenuContext(toolbarContext_);
    }

    if (built && commands_) {
        built = toolBar.Value()->AddCommands(*commands_);
    }

    if (built) {
        built = toolBar.Value()->Build(*app, LevelViewportToolbarMenuName, toolBarHost_);
    }

    if (!built) {
        Log::Warning(LogLevelEditor, "The level viewport tool bar could not be built ({Error})",
                     ErrorCodeName(built.Error()));
        return;
    }

    toolBar_ = Move(toolBar.Value());
    // 새 툴바 크기는 다음 배치가 잰다.
    InvalidateLayout();
}

void LevelViewportPanel::ConnectView() noexcept {
    registration_.Reset();
    // 앞 World의 그림과 글자를 새 World나 안내 글 아래 남기지 않는다(37.13절 4 STD299).
    viewport_->DropSceneImage();
    debugTexts_.Clear();
    World* world = worldSource_->GetWorld();
    if (views_ == nullptr || world == nullptr) {
        return;
    }

    auto added = views_->Add(*world, *this);
    if (!added) {
        Log::Warning(LogLevelEditor,
                     "The level viewport could not join the scene views; it shows no scene "
                     "({Error})",
                     ErrorCodeName(added.Error()));
        return;
    }

    registration_ = Move(added.Value());
}

void LevelViewportPanel::UpdateHint() noexcept {
    const TextLiteral* shown = nullptr;
    if (!worldSource_->IsOpen()) {
        shown = editCamera_.HasValue() ? &LevelViewportNoGameLevelHint : &LevelViewportNoLevelHint;
    } else if (args_.scenes == nullptr || !args_.scenes->IsSceneConnected()) {
        shown = &LevelViewportNoSceneHint;
    }

    if (shown == hintShown_) {
        return;
    }

    if (shown != nullptr) {
        if (auto bound = ui::BindPlainLabel(*hint_, shaper_, Text(*shown), ui::NormalFontSize);
            !bound) {
            Log::Warning(LogLevelEditor, "The level viewport hint could not be shown ({Error})",
                         ErrorCodeName(bound.Error()));
        }
    }

    hintShown_ = shown;
    // 안내 글은 맞음 대상이 아니다(누름은 viewport가 받는다).
    hint_->SetVisibility(shown != nullptr ? ui::Visibility::HitTestInvisible
                                          : ui::Visibility::Collapsed);
    InvalidateLayout();
}

StringView LevelViewportPanel::LightingNoticeText() const noexcept {
    return lightingNoticeBox_->GetVisibility() != ui::Visibility::Collapsed
               ? lightingNotice_->GetText()
               : StringView();
}

void LevelViewportPanel::UpdateLightingNotice() noexcept {
    const usize count = args_.lighting != nullptr ? args_.lighting->UnbuiltCount() : 0;
    if (count != 0) {
        const Text text =
            Text::Format(LevelViewportRebuildLightingText, {{"N", static_cast<int64>(count)}});
        if (auto bound =
                ui::BindPlainLabel(*lightingNotice_, shaper_, text.Clone(), ui::NormalFontSize);
            !bound) {
            Log::Warning(LogLevelEditor,
                         "The level viewport lighting notice could not be shown ({Error})",
                         ErrorCodeName(bound.Error()));
        }
    }

    // 누름은 viewport가 받는다.
    lightingNoticeBox_->SetVisibility(count != 0 ? ui::Visibility::HitTestInvisible
                                                 : ui::Visibility::Collapsed);
    InvalidateLayout();
}

StringView LevelViewportPanel::NavigationNoticeText() const noexcept {
    return navigationNoticeBox_->GetVisibility() != ui::Visibility::Collapsed
               ? navigationNotice_->GetText()
               : StringView();
}

const ui::Element* LevelViewportPanel::LightingNotice() const noexcept {
    return lightingNoticeBox_.Get();
}

const ui::Element* LevelViewportPanel::NavigationNotice() const noexcept {
    return navigationNoticeBox_.Get();
}

void LevelViewportPanel::UpdateNavigationNotice() noexcept {
    const bool isShown = args_.navigation != nullptr && args_.navigation->NeedsRebuild();
    // 누름은 viewport가 받는다.
    navigationNoticeBox_->SetVisibility(isShown ? ui::Visibility::HitTestInvisible
                                                : ui::Visibility::Collapsed);
    InvalidateLayout();
}

void LevelViewportPanel::OnViewChanged() noexcept {
    // 콤보 글(보기 종류·보기 모드)이 따라간다(37.12절 6 — UE 툴바 글 attribute).
    if (toolBar_) {
        toolBar_->RequestRebuild();
    }

    UpdateLightingView();
}

void LevelViewportPanel::UpdateLightingView() noexcept {
    const render::RenderViewMode mode = viewport_->ViewMode();
    if (auto shown = legend_->SetViewMode(mode); !shown) {
        Log::Warning(LogLevelEditor, "The view mode legend could not be shown ({Error})",
                     ErrorCodeName(shown.Error()));
    }

    if (args_.lightingViews == nullptr) {
        return;
    }

    if (auto told = args_.lightingViews->SetViewMode(this, mode); !told) {
        Log::Warning(
            LogLevelEditor, "The view mode {Mode} could not ask for its lighting data ({Error})",
            EditorViewportViewModeCommandOf(mode).name.Source(), ErrorCodeName(told.Error()));
    }

    UpdateLegendNote();
}

void LevelViewportPanel::UpdateLegendNote() noexcept {
    legend_->SetNoteVisible(args_.lightingViews->IsMissingTexelStates());
}

void LevelViewportPanel::SaveViewportSettings() noexcept {
    if (args_.preferences == nullptr) {
        return;
    }

    LevelViewportInstanceSettings value;
    value.realtime = viewport_->ChosenRealtime();
    value.fixedExposure = viewport_->Exposure().fixed;
    value.fixedEv100 = viewport_->Exposure().ev100;
    value.volumeLightmapSamples = viewport_->IsVolumeLightmapSamplesVisible();
    value.virtualTexturePrimitives = viewport_->IsVirtualTexturePrimitivesVisible();
    if (auto saved = args_.preferences->SetViewport(LevelViewportDefaultKey, value); !saved) {
        Log::Warning(LogLevelEditor, "The viewport settings could not be saved ({Error})",
                     ErrorCodeName(saved.Error()));
    }
}

bool LevelViewportPanel::YieldsToTryout(const ui::KeyChord& chord) const noexcept {
    return LevelEditorYieldsToTryout(args_.tryout, args_.commands, chord);
}

} // namespace rocks::editor
