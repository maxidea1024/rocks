#include "SessionSectionEditing.h"

#include "SettingsEditorLog.h"
#include "SettingsSession.h"
#include "SettingsSessionHost.h"
#include "SettingsUndoCommands.h"

#include <Core/Diagnostics/Log.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::editor {

SessionSectionEditing::~SessionSectionEditing() noexcept {
    if (session_ != nullptr) {
        session_ = nullptr;
        host_.Release();
    }
}

Result<UniquePtr<SettingsSectionEditing>> SessionSectionEditing::Make(Allocator& allocator,
                                                                      SettingsSessionHost& host,
                                                                      config::ConfigContext& config,
                                                                      ModuleLoader& modules,
                                                                      TypeId type) noexcept {
    using Made = Result<UniquePtr<SettingsSectionEditing>>;
    auto editing = UniquePtr<SessionSectionEditing>::TryMake(allocator, allocator, host);
    if (!editing) {
        return Made::Failure(editing.Error());
    }

    auto session = host.Acquire(&config, &modules);
    if (!session) {
        return Made::Failure(session.Error());
    }

    // 여기부터는 소멸자가 세션을 놓는다.
    editing.Value()->session_ = session.Value();
    auto opened = session.Value()->Open(type);
    if (!opened) {
        Log::Warning(LogSettingsEditor,
                     "A settings section could not be opened for editing "
                     "({Error})",
                     ErrorCodeName(opened.Error()));
        return Made::Failure(opened.Error());
    }

    editing.Value()->object_ = opened.Value();
    return Made::Success(UniquePtr<SettingsSectionEditing>(Move(editing.Value())));
}

EditDocument& SessionSectionEditing::Document() noexcept {
    return session_->Document();
}

EditCommands& SessionSectionEditing::Commands() noexcept {
    return session_->Commands();
}

InspectorEditGate& SessionSectionEditing::EditGate() noexcept {
    return *session_;
}

bool SessionSectionEditing::CanWrite() const noexcept {
    const SettingsDocument::Proxy* proxy = session_->Document().Find(object_);
    return proxy != nullptr && proxy->writable;
}

const void* SessionSectionEditing::Value() noexcept {
    SettingsDocument& document = session_->Document();
    const SettingsDocument::Proxy* proxy = document.Find(object_);
    if (proxy == nullptr) {
        return nullptr;
    }

    Borrow<SettingsSectionObject> borrow;
    auto value = document.ValueOf(*proxy, borrow);
    if (!value) {
        Log::Warning(LogSettingsEditor, "Settings {Branch}.{Section} could not be read ({Error})",
                     proxy->branch, proxy->section, ErrorCodeName(value.Error()));
        return nullptr;
    }

    return value.Value();
}

void SessionSectionEditing::Flush() noexcept {
    session_->Flush();
}

Result<SharedPtr<ui::CommandList>>
SessionSectionEditing::MakeUndoCommands(const EditorCommands* commands) noexcept {
    return MakeSettingsUndoCommands(allocator_, *session_, commands);
}

} // namespace rocks::editor
