// 식생 모드를 켜고 끄기, 명령, 알림. 입력과 그리기는 FoliageEditorModeInput.cpp다.
#include "FoliageEditorMode.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../FoliageEditorLog.h"
#include "../FoliageEditorWorld.h"
#include "../FoliageEditorWorldService.h"
#include "../Panel/FoliageEditorPanel.h"
#include "../Selection/FoliageSelectionState.h"
#include "FoliageEditCommands.h"
#include "FoliageEditText.h"
#include "FoliageModeSelfCheck.h"
#include "FoliageNotification.h"

#include <Base/Guid.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <Inspector/InspectorViewState.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Panels/PanelContext.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorViewport/Modes/EditorModeDesc.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <Foliage/Display/FoliageWorldSubsystem.h>
#include <Foliage/FoliageAllocator.h>
#include <Localization/Loc.h>
#include <Platform/File.h>
#include <Platform/PlatformMath.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Notifications/NotificationItem.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr Guid FoliageModeCommand{FoliageEditCommandDomain, 100};
constexpr TextLiteral FoliageModeName = Loc("Foliage.Mode.Name", "Foliage");
constexpr ui::VectorImageKey FoliageModeIcon = ui::VectorImageKey::FromPath("Foliage/Mode");

// 단축키 한 번의 걸음이다(UE와 같다).
constexpr float BrushSizeStep = 0.05f;
constexpr float DensityStep = 0.02f;

} // namespace

FoliageEditorMode::FoliageEditorMode(FoliageEditorWorldService& service,
                                     editor::EditorModeManager& modes, FoliageAsk&& ask) noexcept
    : service_(service), modes_(modes), ask_(Move(ask)) {
}

FoliageEditorMode::~FoliageEditorMode() {
    Stop();
}

// --- 켜고 끄기

Result<void> FoliageEditorMode::Enter(const editor::PanelServices& services) noexcept {
    Result<void> started = Start(services);
    if (!started) {
        Stop();
    }

    return started;
}

Result<void> FoliageEditorMode::Start(const editor::PanelServices& services) noexcept {
    editor::EditorLevelSession* const levels = services.levels;
    if (levels == nullptr || !levels->IsOpen() || levels->GetWorld() == nullptr ||
        levels->Document() == nullptr || services.assets == nullptr || !services.assets->IsOpen()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    services_ = &services;
    world_ = levels->GetWorld();
    document_ = levels->Document();
    if (auto made = MakeSession(services); !made) {
        return made;
    }

    if (auto added = document_->History().AddListener(*this); !added) {
        return added;
    }

    isListening_ = true;
    service_.SetPackagesListener(Delegate<void(Span<const AssetId>)>::CreateLambda(
        [this](Span<const AssetId> packages) noexcept {
            session_->OnPackagesChanged(packages);
            modes_.RequestUpdate();
        }));
    BuildCommands(services);
    PauseDensityScaling(true);
    SetPickable(tool_ == FoliageToolKind::Select);
    // 고른 Actor가 남으면 Delete와 F가 무엇을 다루는지 알 수 없다(UE FEdModeFoliage::Enter).
    ClearActorSelection();
    return Result<void>::Success();
}

Result<void> FoliageEditorMode::MakeSession(const editor::PanelServices& services) noexcept {
    const FoliageEditorWorld* const state = service_.Find(*world_);
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const auto seed = TryNewGuid();
    if (!seed) {
        return Result<void>::Failure(seed.Error());
    }

    preferences_.Emplace(services.settings, platform::PhysicalFileSystem());
    sources_.Emplace(services.assets->Packages());
    const FoliageEditorWorldService* const service = &service_;
    FoliageToolContext::Parts parts;
    parts.world = world_;
    parts.history = &document_->History();
    parts.selection = state->selection;
    parts.sources = &*sources_;
    parts.prompter = this;
    parts.canEditLevel =
        Delegate<bool()>::CreateLambda([service]() noexcept { return service->CanEditLevel(); });
    parts.notify = Delegate<void(const FoliageEditNotice&)>::CreateLambda(
        [this](const FoliageEditNotice& notice) noexcept { Notify(notice); });
    parts.gridSize = preferences_->GridSize();
    parts.seed = seed.Value().low;
    auto session = FoliageToolSession::Make(Move(parts));
    if (!session) {
        return Result<void>::Failure(session.Error());
    }

    session_ = Move(session.Value());
    Array<AssetId> turnedOff(FoliageAllocator());
    if (auto read = preferences_->AppendTurnedOff(turnedOff); !read) {
        return read;
    }

    if (auto set = session_->Types().SetTurnedOff(turnedOff.View()); !set) {
        return set;
    }

    session_->SetTool(tool_);
    session_->SetValues(preferences_->Load());
    session_->SetControlType(preferences_->ControlType());
    look_ = preferences_->Look();
    return Result<void>::Success();
}

void FoliageEditorMode::Exit() noexcept {
    // 칠하던 것은 버튼을 뗀 것처럼 남긴다.
    session_->Suspend();
    // 저장하지 못한 까닭은 Save가 로그에 남긴다. 모드는 그대로 끝난다.
    (void)preferences_->Save(session_->Values(), look_, session_->Types().TurnedOff());
    Stop();
}

void FoliageEditorMode::Stop() noexcept {
    if (isListening_) {
        document_->History().RemoveListener(*this);
        service_.SetPackagesListener({});
        isListening_ = false;
    }

    // 켜는 도중에 실패했거나 모드 객체가 먼저 사라지는 때만 열린 획이 남고, 그때는 되돌린다.
    session_.Reset();
    if (world_ != nullptr) {
        PauseDensityScaling(false);
        SetPickable(false);
    }

    commands_ = {};
    sources_.Reset();
    preferences_.Reset();
    ForgetPointer();
    isPlacingKeyDown_ = false;
    shownNotice_ = {};
    document_ = nullptr;
    world_ = nullptr;
    services_ = nullptr;
}

void FoliageEditorMode::PauseDensityScaling(bool isPaused) noexcept {
    if (auto* const foliage = world_->GetSubsystem<FoliageWorldSubsystem>(); foliage != nullptr) {
        foliage->SetDensityScalingPaused(isPaused);
    }
}

void FoliageEditorMode::SetPickable(bool isPickable) noexcept {
    if (auto* const foliage = world_->GetSubsystem<FoliageWorldSubsystem>(); foliage != nullptr) {
        foliage->SetPickable(isPickable);
    }
}

void FoliageEditorMode::ClearActorSelection() noexcept {
    if (auto changed = document_->Selection().Apply(
            {.mode = editor::SelectionMode::Replace, .handles = Span<const ObjectHandle>()});
        !changed) {
        Log::Warning(LogFoliageEditor, "The foliage mode could not clear the selection: {Error}",
                     ErrorCodeName(changed.Error()));
    }
}

void FoliageEditorMode::OnTransactionEvent(const editor::TransactionEvent& event) noexcept {
    // 적용하는 도중일 수 있어 World는 다음 Tick에 읽는다.
    if (session_->OnTransactionEvent(event.kind)) {
        modes_.RequestUpdate();
    }
}

// --- 도구와 값

void FoliageEditorMode::SetTool(FoliageToolKind tool) noexcept {
    tool_ = tool;
    session_->SetTool(tool);
    // 다른 도구로 집을 때는 식생에 가린 메시를 찾는다.
    SetPickable(tool == FoliageToolKind::Select);
    RefreshBrush();
    modes_.RequestUpdate();
}

void FoliageEditorMode::SetValues(const FoliageToolValues& values) noexcept {
    session_->SetValues(values);
    // 필터가 바뀌면 포인터 아래에서 닿는 면이 달라진다.
    RefreshBrush();
    modes_.RequestUpdate();
}

void FoliageEditorMode::SetPaletteLook(const FoliagePaletteLook& look) noexcept {
    look_ = look.Clamped();
    modes_.RequestUpdate();
}

void FoliageEditorMode::SetTypesEnabled(Span<const AssetId> types, bool isEnabled) noexcept {
    for (const AssetId& type : types) {
        (void)session_->Types().SetEnabled(type, isEnabled);
    }

    // 하나씩 놓는 붓의 크기가 켜진 타입을 따른다.
    RefreshBrush();
    modes_.RequestUpdate();
}

bool FoliageEditorMode::CanReflectSelection() const noexcept {
    return session_ && session_->Actions().HasPresentSelection();
}

void FoliageEditorMode::ReflectSelection() noexcept {
    isReflecting_ = true;
    modes_.RequestUpdate();
}

bool FoliageEditorMode::TakeReflectRequest() noexcept {
    const bool isTaken = isReflecting_;
    isReflecting_ = false;
    return isTaken;
}

void FoliageEditorMode::RequestUpdate() noexcept {
    modes_.RequestUpdate();
}

Text FoliageEditorMode::BlockText() const noexcept {
    // 열린 레벨이 없으면 모드가 켜지지 않는다.
    if (!modes_.CanEdit()) {
        return FoliageTryoutBlockText();
    }

    return service_.CanEditLevel()
               ? Text()
               : FoliageEditNoticeText({.kind = FoliageEditNoticeKind::LevelLocked});
}

bool FoliageEditorMode::CanUse(FoliageToolKind tool) const noexcept {
    return IsFoliageSelectionTool(tool) ? modes_.CanEdit() : service_.CanEditLevel();
}

bool FoliageEditorMode::CanRun(FoliageToolCommand command) const noexcept {
    switch (command) {
    case FoliageToolCommand::SelectAll:
    case FoliageToolCommand::SelectInvalid:
        return modes_.CanEdit();
    case FoliageToolCommand::Deselect:
        return modes_.CanEdit() && !session_->Selection().IsEmpty();
    case FoliageToolCommand::RemoveSelected:
        // 지운 것은 되돌릴 때를 위해 고른 채로 남는다. 지울 것이 있는지는 놓인 것을 보아야 안다.
        return service_.CanEditLevel() && session_->Actions().HasPresentSelection();
    }

    return false;
}

void FoliageEditorMode::Run(FoliageToolCommand command) noexcept {
    session_->EndPress();
    FoliageEditActions& actions = session_->Actions();
    switch (command) {
    case FoliageToolCommand::SelectAll:
        actions.SelectAll();
        break;
    case FoliageToolCommand::Deselect:
        actions.ClearSelection();
        break;
    case FoliageToolCommand::SelectInvalid:
        actions.FindInvalid();
        break;
    case FoliageToolCommand::RemoveSelected:
        actions.RemoveSelected();
        break;
    }

    modes_.RequestUpdate();
}

Result<SharedPtr<ui::Element>>
FoliageEditorMode::MakePanel(const editor::PanelContext& context) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto panel = SharedPtr<FoliageEditorPanel>::TryMake(context.allocator, context.allocator,
                                                        context.shaper);
    if (!panel) {
        return Made::Failure(panel.Error());
    }

    if (!detailsState_) {
        // 실패하면 펼침을 기억하지 못할 뿐이다.
        auto state =
            SharedPtr<editor::InspectorViewState>::TryMake(FoliageAllocator(), FoliageAllocator());
        detailsState_ = state ? Move(state.Value()) : SharedPtr<editor::InspectorViewState>();
    }

    auto built =
        panel.Value()->Initialize({.mode = this,
                                   .modes = &modes_,
                                   .services = FoliagePaletteServices::Of(context),
                                   .details = FoliageDetailsServices::Of(context, detailsState_)});
    if (!built) {
        return Made::Failure(built.Error());
    }

    panel_ = panel.Value();
    return Made::Success(Move(panel.Value()));
}

bool FoliageEditorMode::SelfCheck(editor::EditorViewportView& view,
                                  const editor::PanelSelfCheckContext& context) noexcept {
    const SharedPtr<FoliageEditorPanel> panel = panel_.Lock();
    if (!panel || !panel->IsAttached()) {
        Log::Error(LogFoliageEditor, "Foliage mode self-check failed: the panel is open");
        return false;
    }

    FoliageModeSelfCheck check(*this, view, context, *services_, *world_, *document_, *panel,
                               service_.Volumes());
    return check.Run();
}

bool FoliageEditorMode::UsesBrushValues() const noexcept {
    return IsFoliageBrushTool(session_->Tool()) && !session_->IsPlacingOne();
}

void FoliageEditorMode::StepBrushSize(float notches) noexcept {
    if (!UsesBrushValues()) {
        return;
    }

    FoliageToolValues values = session_->Values();
    const float factor = notches < 0.0f ? 1.0f - BrushSizeStep : 1.0f + BrushSizeStep;
    values.brushSize *= platform::PlatformMath::Pow(factor, math::Abs(notches));
    SetValues(values);
}

void FoliageEditorMode::StepPaintDensity(int32 step) noexcept {
    FoliageToolValues values = session_->Values();
    values.paintDensity += DensityStep * static_cast<float>(step);
    SetValues(values);
}

void FoliageEditorMode::StepEraseDensity(int32 step) noexcept {
    FoliageToolValues values = session_->Values();
    values.eraseDensity += DensityStep * static_cast<float>(step);
    SetValues(values);
}

void FoliageEditorMode::BuildCommands(const editor::PanelServices& services) noexcept {
    const ui::CommandSet* const set = services.commands != nullptr
                                          ? services.commands->FindSet(FoliageEditCommandSetName)
                                          : nullptr;
    if (set == nullptr) {
        Log::Warning(LogFoliageEditor,
                     "The foliage commands are not registered; the foliage brush has no keys");
        return;
    }

    auto list = SharedPtr<ui::CommandList>::TryMake(FoliageAllocator(), FoliageAllocator(), *set,
                                                    services.commands->Bindings());
    Result<void> mapped = list ? Result<void>::Success() : Result<void>::Failure(list.Error());
    const auto map = [&](const Guid& id, const auto& run) noexcept {
        if (mapped) {
            const auto canRun = [this]() noexcept { return modes_.CanEdit() && UsesBrushValues(); };
            mapped = list.Value()->Map(id, {.execute = Delegate<void()>::CreateLambda(run),
                                            .canExecute = Delegate<bool()>::CreateLambda(canRun),
                                            .repeat = true});
        }
    };
    map(FoliageDecreaseBrushSizeCommand, [this]() noexcept { StepBrushSize(-1.0f); });
    map(FoliageIncreaseBrushSizeCommand, [this]() noexcept { StepBrushSize(1.0f); });
    map(FoliageDecreasePaintDensityCommand, [this]() noexcept { StepPaintDensity(-1); });
    map(FoliageIncreasePaintDensityCommand, [this]() noexcept { StepPaintDensity(1); });
    map(FoliageDecreaseEraseDensityCommand, [this]() noexcept { StepEraseDensity(-1); });
    map(FoliageIncreaseEraseDensityCommand, [this]() noexcept { StepEraseDensity(1); });
    if (mapped) {
        mapped = list.Value()->Map(
            FoliageReflectSelectionCommand,
            {.execute = Delegate<void()>::CreateRaw(this, &FoliageEditorMode::ReflectSelection),
             .canExecute =
                 Delegate<bool()>::CreateRaw(this, &FoliageEditorMode::CanReflectSelection)});
    }

    if (!mapped) {
        Log::Warning(LogFoliageEditor,
                     "The foliage keys could not be connected: {Error}; the foliage brush has no "
                     "keys",
                     ErrorCodeName(mapped.Error()));
        return;
    }

    commands_ = Move(list.Value());
}

SharedPtr<const ui::CommandList> FoliageEditorMode::Commands() const noexcept {
    return commands_;
}

// --- 사람에게 알리기

void FoliageEditorMode::Notify(const FoliageEditNotice& notice) noexcept {
    if (services_ == nullptr || services_->notifications == nullptr) {
        return;
    }

    if (const SharedPtr<ui::NotificationItem> shown = shownNotice_.Lock();
        shown && !shown->IsFadingOut() && shownKind_ == notice.kind) {
        // 수만 달라졌을 수 있다. 같은 까닭을 여러 줄로 쌓지 않는다.
        if (auto changed = shown->SetText(FoliageEditNoticeText(notice)); changed) {
            shown->ExpireAndFadeout();
            return;
        }
    }

    auto added =
        services_->notifications->Add(MakeFoliageNotification(notice, *services_->notifications));
    if (!added) {
        Log::Warning(LogFoliageEditor, "A foliage notice could not be shown: {Error}",
                     ErrorCodeName(added.Error()));
        return;
    }

    shownNotice_ = added.Value();
    shownKind_ = notice.kind;
}

void FoliageEditorMode::AskFill(uint64 count, Delegate<void()>&& accept) noexcept {
    if (askOrigin_ != nullptr) {
        Ask(*askOrigin_, FoliageFillQuestion(count), Move(accept));
    }
}

void FoliageEditorMode::Ask(const ui::Element& from, const FoliageQuestion& question,
                            Delegate<void()>&& accept) noexcept {
    ask_.ExecuteIfBound(from, services_->shaper, question, Move(accept));
}

// --- 등록

Result<editor::EditorModeToken> RegisterFoliageEditorMode(editor::EditorModeManager& modes,
                                                          FoliageEditorWorldService& service,
                                                          ModuleLease lease) noexcept {
    service.SetModes(modes);
    const auto make =
        [&modes, &service](Allocator& allocator) noexcept -> Result<UniquePtr<editor::EditorMode>> {
        using Made = Result<UniquePtr<editor::EditorMode>>;
        auto mode = UniquePtr<FoliageEditorMode>::TryMake(
            allocator, service, modes, FoliageAsk::CreateStatic(&AskFoliageQuestion));
        return mode ? Made::Success(Move(mode.Value())) : Made::Failure(mode.Error());
    };

    return modes.Register(
        {.id = FoliageEditorMode::Id,
         .displayName = Text(FoliageModeName),
         .icon = FoliageModeIcon,
         .command = FoliageModeCommand,
         .order = FoliageEditorMode::Order,
         .make = Delegate<Result<UniquePtr<editor::EditorMode>>(Allocator&)>::CreateLambda(make),
         .lease = Move(lease)});
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
