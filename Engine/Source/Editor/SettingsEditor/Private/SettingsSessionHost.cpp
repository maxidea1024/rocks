#include "SettingsSessionHost.h"

#include "SettingsEditorLog.h"

#include <Core/Diagnostics/Log.h>

namespace rocks::editor {

SettingsSessionHost::SettingsSessionHost(Allocator& allocator, const SettingsSections& overrides,
                                         platform::FileSystem& files) noexcept
    : allocator_(allocator), overrides_(overrides), files_(files) {
}

SettingsSessionHost::~SettingsSessionHost() noexcept {
    Shutdown();
}

Result<SettingsSession*> SettingsSessionHost::Acquire(config::ConfigContext* settings,
                                                      ModuleLoader* modules) noexcept {
    if (session_ != nullptr) {
        ++users_;
        return Result<SettingsSession*>::Success(session_.Get());
    }

    if (settings == nullptr || modules == nullptr) {
        Log::Warning(LogSettingsEditor,
                     "The settings screen needs the host settings and the module loader");
        return Result<SettingsSession*>::Failure(ErrorCode::NotFound);
    }

    auto types = UniquePtr<SettingsTypes>::TryMake(allocator_, allocator_);
    if (!types) {
        return Result<SettingsSession*>::Failure(types.Error());
    }

    types_ = Move(types.Value());
    auto started = [&]() noexcept -> Result<void> {
        if (auto attached = types_->Attach(*modules); !attached) {
            return attached;
        }

        auto session = UniquePtr<SettingsSession>::TryMake(allocator_, allocator_, *settings,
                                                           types_->Types(), files_, overrides_);
        if (!session) {
            return Result<void>::Failure(session.Error());
        }

        session_ = Move(session.Value());
        return session_->Start();
    }();
    if (!started) {
        Log::Error(LogSettingsEditor, "The settings session could not start ({Error})",
                   ErrorCodeName(started.Error()));
        Shutdown();
        return Result<SettingsSession*>::Failure(started.Error());
    }

    users_ = 1;
    return Result<SettingsSession*>::Success(session_.Get());
}

void SettingsSessionHost::Release() noexcept {
    if (users_ == 0) {
        return;
    }

    --users_;
    if (users_ == 0) {
        Shutdown();
    }
}

void SettingsSessionHost::Shutdown() noexcept {
    // 세션(대리 Registry)이 형식 등록부를 쓰므로 먼저 내린다.
    session_ = nullptr;
    types_ = nullptr;
    users_ = 0;
}

} // namespace rocks::editor
