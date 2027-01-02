#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SkeletalMeshModeling.h"

#include "MeshModelingEditorLog.h"
#include "MeshModelingPreferences.h"
#include "MeshModelingWindows.h"
#include "SkeletalMeshModelingSelfCheck.h"
#include "Toolbox/MeshToolOverlay.h"
#include "Toolbox/MeshToolbox.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorMesh/MeshEditorHost.h>
#include <EditorMesh/MeshEditorIds.h>
#include <Localization/Loc.h>
#include <MeshModelingTools/MeshToolRegistry.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Docking/DockTabSpawners.h>

namespace rocks::editor {

namespace {

constexpr StringView ToolboxTab = "SkeletalMeshEditor.Toolbox";
constexpr TextLiteral ToolboxTitle = Loc("MeshTools.Toolbox", "Toolbox");
constexpr ui::VectorImageKey ToolboxIcon =
    ui::VectorImageKey::FromPath("MeshModeling/EditingTools");
// Toolbox 기둥의 몫이다(UE SkeletalMeshEditorMode.cpp 62–70행).
constexpr float ToolboxShare = 0.2f;
constexpr StringView FirstGroup = "Skin";

constexpr TextLiteral UnappliedText =
    Loc("MeshTools.TurnOff.Unapplied",
        "The mesh has {Count, plural, one {# unapplied change} other {# unapplied changes}}. "
        "Would you like to apply before closing the editing tools?");

} // namespace

Result<UniquePtr<MeshEditorExtension>>
SkeletalMeshModeling::Make(Allocator& allocator, MeshEditorHost& host,
                           const SkeletalMeshModelingServices& services) noexcept {
    using Made = Result<UniquePtr<MeshEditorExtension>>;
    if (services.tools == nullptr || services.workers == nullptr ||
        services.preferences == nullptr || services.windows == nullptr ||
        services.editors == nullptr) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    auto made = UniquePtr<SkeletalMeshModeling>::TryMake(allocator, allocator, host, services);
    if (!made) {
        return Made::Failure(made.Error());
    }

    if (auto started = made.Value()->Start(); !started) {
        return Made::Failure(started.Error());
    }

    return Made::Success(UniquePtr<MeshEditorExtension>(Move(made.Value())));
}

SkeletalMeshModeling::SkeletalMeshModeling(Allocator& allocator, MeshEditorHost& host,
                                           const SkeletalMeshModelingServices& services) noexcept
    : allocator_(allocator), host_(host), services_(services), group_(allocator),
      resumed_(allocator), editing_(allocator, host, *services.tools, *services.workers),
      preview_(allocator, host, editing_) {
}

SkeletalMeshModeling::~SkeletalMeshModeling() noexcept {
    editing_.SetOnChanged({});
    editing_.SetEditSettler({});
    if (isListening_) {
        editing_.Session().RemoveListener(*this);
    }

    if (link_) {
        link_->modeling = nullptr;
        services_.windows->Remove(*link_);
    }

    if (question_) {
        (void)question_->Close();
    }

    // 탭과 창이 요소를 더 오래 쥘 수 있다.
    if (overlay_) {
        overlay_->Release();
    }

    if (toolbox_) {
        toolbox_->Release();
    }

    // 설정 문맥은 셸의 것이다. 쓰는 창이 없으면 놓는다.
    if (services_.windows->IsEmpty()) {
        services_.preferences->Detach();
    }
}

Result<void> SkeletalMeshModeling::Start() noexcept {
    if (auto named = group_.TryAssign(FirstGroup); !named) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (config::ConfigContext* const settings = host_.Settings(); settings != nullptr) {
        // 붙지 않아도 이번 실행의 값으로 쓴다(까닭은 로그에 남는다).
        (void)services_.preferences->Attach(*settings);
    }

    auto link = SharedPtr<SkeletalMeshModelingLink>::TryMake(allocator_);
    if (!link) {
        return Result<void>::Failure(link.Error());
    }

    link_ = Move(link.Value());
    link_->modeling = this;
    if (auto added = services_.windows->Add(host_.Docks(), link_); !added) {
        return added;
    }

    if (auto listening = editing_.Session().AddListener(*this); !listening) {
        return listening;
    }

    isListening_ = true;
    if (auto made = MakeElements(); !made) {
        return made;
    }

    editing_.SetOnChanged(Delegate<void()>::CreateLambda([this]() noexcept { RefreshElements(); }));
    editing_.SetEditSettler(Delegate<void(bool)>::CreateLambda(
        [this](bool keeps) noexcept { toolbox_->SettleSettings(keeps); }));
    if (!services_.preferences->EditingTools()) {
        if (auto off = editing_.SetEnabled(false); !off) {
            return off;
        }
    }

    return editing_.Open();
}

Result<void> SkeletalMeshModeling::MakeElements() noexcept {
    auto toolbox = SharedPtr<MeshToolbox>::TryMake(allocator_, allocator_, host_.Shaper(), link_);
    auto overlay =
        SharedPtr<MeshToolOverlay>::TryMake(allocator_, allocator_, host_.Shaper(), link_);
    if (!toolbox || !overlay) {
        return Result<void>::Failure(!toolbox ? toolbox.Error() : overlay.Error());
    }

    toolbox_ = Move(toolbox.Value());
    overlay_ = Move(overlay.Value());
    auto built = toolbox_->Initialize(
        {.editors = services_.editors, .layouts = services_.layouts, .lease = host_.Lease()});
    if (built) {
        built = overlay_->Initialize(host_.Lease());
    }

    return built ? host_.SetViewportOverlay(SharedPtr<ui::Element>(overlay_)) : Move(built);
}

Result<void> SkeletalMeshModeling::RegisterTabs(ui::DockManager& docks) noexcept {
    auto spawner = ui::MakeDockTabSpawner(allocator_, host_.Shaper(), ToolboxTitle,
                                          SharedPtr<ui::Element>(toolbox_), host_.Lease());
    if (!spawner) {
        return Result<void>::Failure(spawner.Error());
    }

    auto ready = docks.RegisterSpawner(ToolboxTab, Text(ToolboxTitle), {}, ui::DockRole::Panel,
                                       true, true, Move(spawner.Value()));
    if (ready) {
        ready = docks.SetTabIcon(ToolboxTab, ToolboxIcon);
    }

    if (ready) {
        ready = docks.DockAtEdge(ToolboxTab, ui::DockSide::Left, ToolboxShare);
    }

    return ready ? docks.SetHideTabWell(ToolboxTab, true) : Move(ready);
}

// --- 화면의 단추

bool SkeletalMeshModeling::CanToggleTools() const noexcept {
    return host_.CanEditLod(host_.Lod());
}

bool SkeletalMeshModeling::AreToolsOn() const noexcept {
    return editing_.IsEnabled() && CanToggleTools();
}

void SkeletalMeshModeling::SetToolsOn(bool on) noexcept {
    if (on == editing_.IsEnabled()) {
        return;
    }

    if (on) {
        auto enabled = editing_.SetEnabled(true);
        Report("turn on the editing tools", enabled);
        KeepToolsOn(editing_.IsEnabled());
        return;
    }

    MeshToolSession& session = editing_.Session();
    auto ended = session.IsActive() ? session.EndIfAble(false) : Result<void>::Success();
    if (ended && session.IsActive()) {
        ended = Result<void>::Failure(ErrorCode::Busy);
    }

    if (ended) {
        ended = editing_.UnappliedCount() != 0 ? AskBeforeTurningOff() : TurnOff();
    }

    Report("turn off the editing tools", ended);
}

Result<void> SkeletalMeshModeling::AskBeforeTurningOff() noexcept {
    if (question_ && question_->IsOpen()) {
        return Result<void>::Success();
    }

    auto dialog = SharedPtr<ui::MessageDialog>::TryMake(allocator_, allocator_, host_.Shaper(),
                                                        ui::Platform{});
    if (!dialog) {
        return Result<void>::Failure(dialog.Error());
    }

    auto opened = dialog.Value()->Initialize(
        {.type = ui::AppMessageType::YesNoCancel,
         .message = Text::Format(UnappliedText, {{"Count", editing_.UnappliedCount()}})});
    if (opened) {
        opened =
            dialog.Value()->Show(*overlay_, ui::MessageDialog::ResultCallback::CreateLambda(
                                                [link = link_](ui::AppReturnType answer) noexcept {
                                                    if (link->modeling != nullptr) {
                                                        link->modeling->TakeAnswer(answer);
                                                    }
                                                }));
    }

    if (opened) {
        question_ = Move(dialog.Value());
    }

    return opened;
}

void SkeletalMeshModeling::TakeAnswer(ui::AppReturnType answer) noexcept {
    if (answer != ui::AppReturnType::Yes && answer != ui::AppReturnType::No) {
        return;
    }

    auto done = answer == ui::AppReturnType::Yes ? editing_.FinishAndApply() : editing_.Discard();
    if (done) {
        done = TurnOff();
    }

    Report("turn off the editing tools", done);
}

Result<void> SkeletalMeshModeling::TurnOff() noexcept {
    auto off = editing_.SetEnabled(false);
    if (off) {
        KeepToolsOn(false);
    }

    return off;
}

void SkeletalMeshModeling::KeepToolsOn(bool on) noexcept {
    // 실패는 설정 쪽이 로그로 남긴다. 이 창은 바뀐 대로 둔다.
    (void)services_.preferences->SetEditingTools(on);
}

bool SkeletalMeshModeling::CanStartTool(StringView id) const noexcept {
    return editing_.IsReady() && editing_.Session().CanStart(id);
}

void SkeletalMeshModeling::StartTool(StringView id) noexcept {
    Report("start the mesh tool", editing_.Session().Start(id));
}

void SkeletalMeshModeling::AcceptTool(bool applies) noexcept {
    editing_.Session().SetAppliesOnAccept(applies);
    Report("accept the mesh tool", editing_.Session().AcceptOrComplete());
}

void SkeletalMeshModeling::CancelTool() noexcept {
    Report("cancel the mesh tool", editing_.Session().CancelOrComplete());
}

bool SkeletalMeshModeling::CanApply() const noexcept {
    return !editing_.Session().IsActive() && editing_.UnappliedCount() != 0;
}

void SkeletalMeshModeling::ApplyChanges() noexcept {
    Report("apply the mesh changes", editing_.Apply());
}

void SkeletalMeshModeling::DiscardChanges() noexcept {
    Report("discard the mesh changes", editing_.Discard());
}

void SkeletalMeshModeling::SelectGroup(StringView group) noexcept {
    if (auto named = group_.TryAssign(group); !named) {
        Report("show the tool group", Result<void>::Failure(ErrorCode::OutOfMemory));
        return;
    }

    toolbox_->OnGroupChanged();
}

void SkeletalMeshModeling::Report(StringView action, const Result<void>& result) const noexcept {
    if (!result) {
        Log::Warning(LogMeshModelingEditor, "Could not {Action} ({Error})", action,
                     ErrorCodeName(result.Error()));
    }
}

// --- 창

EditorPreviewViewportTool* SkeletalMeshModeling::ViewportTool() noexcept {
    return &editing_.Session();
}

void SkeletalMeshModeling::Tick(double seconds) noexcept {
    editing_.Tick(seconds);
    preview_.Update();
}

bool SkeletalMeshModeling::NeedsTick() const noexcept {
    return editing_.Session().NeedsTick();
}

bool SkeletalMeshModeling::IsToolActive() const noexcept {
    return editing_.Session().IsActive();
}

Result<void> SkeletalMeshModeling::BeforeMeshEdit() noexcept {
    return editing_.FinishAndApply();
}

Result<void> SkeletalMeshModeling::BeforeSave() noexcept {
    resumed_.Clear();
    if (editing_.Session().IsActive() && !resumed_.TryAssign(editing_.Session().ActiveId())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto applied = editing_.FinishAndApply();
    if (!applied) {
        resumed_.Clear();
    }

    return applied;
}

void SkeletalMeshModeling::AfterSave() noexcept {
    if (!resumed_.IsEmpty() && !editing_.Session().IsActive()) {
        StartTool(resumed_.View());
    }

    resumed_.Clear();
}

bool SkeletalMeshModeling::HasUnapplied() const noexcept {
    const MeshToolSession& session = editing_.Session();
    return editing_.UnappliedCount() != 0 || (session.IsActive() && session.CanAccept());
}

Result<void> SkeletalMeshModeling::ApplyBeforeClose() noexcept {
    return editing_.FinishAndApply();
}

bool SkeletalMeshModeling::SelfCheck(const PanelSelfCheckContext& context) noexcept {
    return CheckSkeletalMeshModeling(*this, context);
}

void SkeletalMeshModeling::RefreshElements() noexcept {
    toolbox_->ScheduleRefresh();
    overlay_->ScheduleRefresh();
}

void SkeletalMeshModeling::OnToolStarted(MeshToolSession& session) noexcept {
    (void)session;
    toolbox_->OnToolActiveChanged(true);
    RefreshElements();
}

void SkeletalMeshModeling::OnToolEnded(MeshToolSession& session, StringView id,
                                       MeshToolEnd end) noexcept {
    (void)session;
    (void)id;
    (void)end;
    toolbox_->OnToolActiveChanged(false);
    RefreshElements();
}

void SkeletalMeshModeling::OnToolSettingsChanged(MeshToolSession& session) noexcept {
    (void)session;
    RefreshElements();
}

void SkeletalMeshModeling::OnToolListChanged(MeshToolSession& session) noexcept {
    (void)session;
    // 놓인 도구의 이름과 아이콘을 더 쥐지 않는다.
    toolbox_->DropTools();
    overlay_->DropTool();
    RefreshElements();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
