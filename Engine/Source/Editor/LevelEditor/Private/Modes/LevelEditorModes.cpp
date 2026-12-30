// 레벨 편집기의 편집 모드 관리자를 셸과 레벨 세션에 잇는 몫(Docs/Design/RocksStrata 51장).
#include "LevelEditorModes.h"

#include "../LevelEditorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Shell/ShellTryoutState.h>
#include <EditorViewport/Modes/EditorMode.h>
#include <Localization/Loc.h>
#include <UiFramework/Notifications/NotificationItem.h>
#include <World/Component.generated.h>
#include <World/World.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral ModeFailedText =
    Loc("LevelEditor.Modes.ActivationFailed", "The {Mode} mode could not be started");
// 알림이 사라질 때까지의 초다(Tryout 시작 실패 알림과 같다).
constexpr float ModeFailedExpire = 6.0f;

} // namespace

LevelEditorModes::LevelEditorModes(Allocator& allocator) noexcept
    : allocator_(allocator), modes_(allocator) {
}

LevelEditorModes::~LevelEditorModes() noexcept {
    Stop();
}

Result<void> LevelEditorModes::Start(ShellExtensions& extensions,
                                     EditorNotifications& notifications) noexcept {
    if (extensions_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (auto listening = modes_.AddListener(*this); !listening) {
        return listening;
    }

    // 셸 실행이 끝나기 직전이다. 레벨 세션과 셸 재료가 아직 살아 있다.
    auto detaching = extensions.OnDetaching().TryAddLambda([this]() noexcept {
        modes_.LeaveForWorldEnd();
        Disconnect();
    });
    if (!detaching) {
        modes_.RemoveListener(*this);
        return Result<void>::Failure(detaching.Error());
    }

    extensions_ = &extensions;
    notifications_ = &notifications;
    detaching_ = detaching.Value();
    modes_.SetServices(
        Delegate<const PanelServices*()>::CreateLambda([this]() noexcept { return Services(); }));
    modes_.SetBlockQuery(
        Delegate<EditorModeBlock()>::CreateLambda([this]() noexcept { return Block(); }));
    return Result<void>::Success();
}

void LevelEditorModes::Stop() noexcept {
    if (extensions_ == nullptr) {
        return;
    }

    modes_.LeaveForWorldEnd();
    Disconnect();
    modes_.SetServices({});
    modes_.SetBlockQuery({});
    (void)extensions_->OnDetaching().Remove(detaching_);
    modes_.RemoveListener(*this);
    detaching_ = {};
    notifications_ = nullptr;
    extensions_ = nullptr;
}

const PanelServices* LevelEditorModes::Services() noexcept {
    const PanelServices* services = extensions_->Services();
    if (services == nullptr || services->levels == nullptr) {
        return nullptr;
    }

    if (auto connected = Connect(*services); !connected) {
        Log::Error(LogLevelEditor,
                   "The editor modes could not watch the level session; no mode can be started "
                   "({Error})",
                   ErrorCodeName(connected.Error()));
        return nullptr;
    }

    return services;
}

EditorModeBlock LevelEditorModes::Block() const noexcept {
    const PanelServices* services = extensions_->Services();
    if (services == nullptr || services->levels == nullptr || !services->levels->IsOpen()) {
        return EditorModeBlock::NoLevel;
    }

    return services->tryout != nullptr && services->tryout->IsTryoutInProgress()
               ? EditorModeBlock::Tryout
               : EditorModeBlock::None;
}

Result<void> LevelEditorModes::Connect(const PanelServices& services) noexcept {
    if (session_ != nullptr) {
        return Result<void>::Success();
    }

    MulticastDelegate<void()>* tryoutChanged =
        services.tryout != nullptr ? services.tryout->OnChanged() : nullptr;
    if (tryoutChanged != nullptr) {
        auto added = tryoutChanged->TryAddLambda([this]() noexcept { modes_.RequestUpdate(); });
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        tryoutChanged_ = added.Value();
    }

    if (auto listening = services.levels->AddListener(*this); !listening) {
        if (tryoutChanged != nullptr) {
            (void)tryoutChanged->Remove(tryoutChanged_);
            tryoutChanged_ = {};
        }

        return listening;
    }

    session_ = services.levels;
    tryout_ = services.tryout;
    session_->Commands().SetSelectionFilter(
        SelectionFilter::CreateLambda([this](DocumentId document, ObjectHandle object) noexcept {
            return AllowsSelection(document, object);
        }));
    return Result<void>::Success();
}

void LevelEditorModes::Disconnect() noexcept {
    if (session_ == nullptr) {
        return;
    }

    session_->Commands().SetSelectionFilter({});
    session_->RemoveListener(*this);
    session_ = nullptr;
    if (MulticastDelegate<void()>* changed = tryout_ != nullptr ? tryout_->OnChanged() : nullptr;
        changed != nullptr) {
        (void)changed->Remove(tryoutChanged_);
    }

    tryoutChanged_ = {};
    tryout_ = nullptr;
}

void LevelEditorModes::OnLevelClosing(EditorLevelSession&) noexcept {
    modes_.LeaveForWorldEnd();
}

void LevelEditorModes::OnLevelChanged(EditorLevelSession&) noexcept {
    // 레벨이 생기거나 사라져 켤 수 있는 모드가 달라졌다.
    modes_.RequestUpdate();
}

bool LevelEditorModes::AllowsSelection(DocumentId document, ObjectHandle object) const noexcept {
    const EditorMode* mode = modes_.Active();
    const WorldDocument* level = session_->Document();
    if (mode == nullptr || level == nullptr || level->Id() != document) {
        return true;
    }

    // 컴포넌트는 그 주인 Actor로 묻는다. 읽지 못하면 Actor다.
    World* world = session_->GetWorld();
    if (world != nullptr) {
        auto owner = world->With<Component>(
            object, [](Component& component) noexcept { return component.GetOwner(); });
        if (owner && !owner.Value().IsNull()) {
            return mode->AllowsSelection(owner.Value());
        }
    }

    return mode->AllowsSelection(object);
}

void LevelEditorModes::OnModeActivationFailed(EditorModeManager& modes, StringView id,
                                              ErrorCode error) noexcept {
    Text name = Text::FromValue(id);
    for (usize index = 0; index < modes.Count(); ++index) {
        const EditorModeItem item = modes.At(index);
        if (item.id == id && item.displayName != nullptr) {
            name = item.displayName->Clone();
        }
    }

    ui::NotificationInfo info(allocator_);
    info.text = ModeFailedText.Format({{"Mode", Move(name)}});
    info.subText = Text::FromValue(ErrorCodeName(error));
    info.defaultState = ui::NotificationCompletionState::Fail;
    info.expireDuration = ModeFailedExpire;
    (void)notifications_->AddShowLogLink(info);
    // 띄우지 못하면 Add가 원인 Warning을 남긴다.
    (void)notifications_->Add(Move(info));
}

} // namespace rocks::editor
