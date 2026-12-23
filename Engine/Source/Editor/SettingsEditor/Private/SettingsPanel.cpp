#include "SettingsPanel.h"

#include "SettingsEditorLog.h"
#include "SettingsSession.h"
#include "SettingsSessionHost.h"
#include "SettingsView.h"

#include <Core/Diagnostics/Log.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Panels/PanelContext.h>
#include <Localization/Loc.h>
#include <UiCore/KeyEvent.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 세션이 없을 때의 안내 글이다(31장 세부 13 — 설정 문맥·모듈 로더가 없는 실행).
constexpr TextLiteral SettingsPanelUnavailableText =
    Loc("SettingsEditor.Panel.Unavailable", "Settings are not available in this run");

// 안내 글 여백이다.
constexpr float SettingsPanelMessageMargin = 8.0f;

} // namespace

SettingsPanel::SettingsPanel(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                             ui::Platform platform) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), platform_(platform) {
}

SettingsPanel::~SettingsPanel() noexcept {
    frameTimer_.Reset();
    ReleaseSession();
}

Result<void> SettingsPanel::Initialize(const SettingsPanelArgs& args,
                                       const PanelContext& context) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (args.host == nullptr || args.editors == nullptr || !shaper_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    host_ = args.host;
    container_ = args.container;
    panelId_ = args.panelId;
    initialized_ = true;
    auto session = host_->Acquire(context.settings, context.modules);
    if (!session) {
        // 이유는 host가 남겼다(Warning·Error) — 패널은 안내 글만 보인다.
        auto label = ui::MakePlainLabel(allocator_, shaper_, Text(SettingsPanelUnavailableText),
                                        ui::NormalFontSize);
        if (!label) {
            return Result<void>::Failure(label.Error());
        }

        message_ = label.Value();
        return TryAddChild(message_);
    }

    session_ = session.Value();
    auto view = SharedPtr<SettingsView>::TryMake(allocator_, allocator_, shaper_, platform_);
    if (!view) {
        ReleaseSession();
        return Result<void>::Failure(view.Error());
    }

    auto ready = view.Value()->Initialize({.session = session_,
                                           .container = args.container,
                                           .editors = args.editors,
                                           .layouts = args.layouts,
                                           .viewId = args.panelId,
                                           .notices = args.host->Notices(),
                                           .startupProject = context.startupProject,
                                           .notifications = context.notifications});
    if (ready) {
        ready = TryAddChild(view.Value());
    }

    if (ready) {
        view_ = view.Value();
        ready = BuildCommands(context.commands);
    }

    if (!ready) {
        view.Value()->Release();
        view_.Reset();
        ReleaseSession();
    }

    return ready;
}

Result<void> SettingsPanel::BuildCommands(EditorCommands* commands) noexcept {
    const ui::CommandSet* generic =
        commands != nullptr ? commands->FindSet(GenericCommandSetName) : nullptr;
    if (generic == nullptr) {
        // 목록 없이 간다 — 설정 Undo·Redo 키가 빠진다(26.5절 4와 같다).
        Log::Warning(LogSettingsEditor,
                     "The settings panel has no Generic command set; Undo and Redo keys are "
                     "unavailable");
        return Result<void>::Success();
    }

    auto list =
        SharedPtr<ui::CommandList>::TryMake(allocator_, allocator_, *generic, commands->Bindings());
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    // 켜짐은 늘 참이다 — 설정 기록이 비어도 키를 먹어 레벨 기록부(창 목록)로 넘기지 않는다.
    SettingsPanel* self = this;
    auto mapped = list.Value()->Map(
        GenericUndoCommand,
        {.execute = Delegate<void()>::CreateLambda([self]() noexcept { self->Undo(); }),
         .canExecute = Delegate<bool()>::CreateLambda([]() noexcept { return true; })});
    if (mapped) {
        mapped = list.Value()->Map(
            GenericRedoCommand,
            {.execute = Delegate<void()>::CreateLambda([self]() noexcept { self->Redo(); }),
             .canExecute = Delegate<bool()>::CreateLambda([]() noexcept { return true; })});
    }

    if (!mapped) {
        return mapped;
    }

    commands_ = Move(list.Value());
    return Result<void>::Success();
}

void SettingsPanel::Undo() noexcept {
    if (session_ == nullptr) {
        return;
    }

    TransactionHistory& history = session_->Document().History();
    if (!history.CanUndo().allowed) {
        return;
    }

    if (auto undone = history.Undo(); !undone) {
        Log::Warning(LogSettingsEditor, "The settings change could not be undone ({Error})",
                     ErrorCodeName(undone.Error()));
    }
}

void SettingsPanel::Redo() noexcept {
    if (session_ == nullptr) {
        return;
    }

    TransactionHistory& history = session_->Document().History();
    if (!history.CanRedo().allowed) {
        return;
    }

    if (auto redone = history.Redo(); !redone) {
        Log::Warning(LogSettingsEditor, "The settings change could not be redone ({Error})",
                     ErrorCodeName(redone.Error()));
    }
}

void SettingsPanel::StartFrameWork() noexcept {
    if (frameTimer_ || session_ == nullptr) {
        return;
    }

    ui::Application* app = ui::Application::Find(*this);
    const SharedPtr<ui::Element> self = Parent() ? Parent()->FindChild(this) : SharedPtr<Element>{};
    if (app == nullptr || !self) {
        return;
    }

    // 세션의 밀린 기록 비우기·다시 읽기(31장 세부 10)와 쓰기 뒤 절 머리 저장 줄(세부 14 c2)을
    // 프레임마다 처리한다.
    auto timer =
        app->StartFrameTimer(self, Delegate<void(double)>::CreateLambda([this](double) noexcept {
                                 if (session_ != nullptr && session_->HasPending()) {
                                     session_->Flush();
                                 }

                                 if (view_) {
                                     view_->Refresh();
                                 }
                             }));
    if (!timer) {
        Log::Warning(LogSettingsEditor, "The settings panel frame work could not start ({Error})",
                     ErrorCodeName(timer.Error()));
        return;
    }

    frameTimer_ = Move(timer.Value());
}

void SettingsPanel::ReleaseSession() noexcept {
    if (view_) {
        view_->Release();
    }

    if (session_ != nullptr) {
        session_ = nullptr;
        host_->Release();
    }
}

Vec2 SettingsPanel::ComputeDesiredSize(float) const noexcept {
    if (view_) {
        return view_->GetDesiredSize();
    }

    return message_ ? message_->GetDesiredSize() : Vec2{};
}

Result<void> SettingsPanel::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    StartFrameWork();
    if (view_) {
        return view_->ArrangeIfNeeded(
            geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}));
    }

    if (message_) {
        return message_->ArrangeIfNeeded(geometry.MakeChild(
            message_->GetDesiredSize(),
            {1, 0, 0, 1, SettingsPanelMessageMargin, SettingsPanelMessageMargin}, {}, {}));
    }

    return Result<void>::Success();
}

ui::KeyReply SettingsPanel::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    // 범위 목록에 묻는다(편집 중인 글자 상자가 먼저 받는다 — 26장 STD88).
    if (key.input.type == input::InputEventType::KeyDown && commands_ &&
        commands_->Process(key.chord, key.input.repeat)) {
        return ui::KeyReply::Handled();
    }

    return Element::OnKeyEvent(key);
}

} // namespace rocks::editor
