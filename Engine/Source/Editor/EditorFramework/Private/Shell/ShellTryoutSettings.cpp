#include "ShellTryoutSettings.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <HostConfig/HostSettings.h>

namespace rocks::editor {

ShellTryoutSettings::ShellTryoutSettings(Allocator& allocator,
                                         const config::ConfigContext* shellSettings,
                                         ShellTryoutSettingsBoot boot) noexcept
    : allocator_(allocator), shellSettings_(shellSettings), boot_(boot) {
}

ShellTryoutSettings::~ShellTryoutSettings() = default;

bool ShellTryoutSettings::Boot(Span<const ShellSettingAssignment> assignments) noexcept {
    Release();
    if (boot_.boot == nullptr) {
        Log::Info(LogEditorFramework, "Tryout runs without its own settings context");
        return true;
    }

    if (shellSettings_ == nullptr) {
        Log::Error(LogEditorFramework,
                   "The host gives a Tryout settings boot but no shell settings context; Tryout "
                   "runs without its own settings context");
        return true;
    }

    // 셸 설정 pool을 나눈다(40.12절 SN1a — Tryout 설정 Name과 Tryout World Name을 그대로 견준다).
    auto made = UniquePtr<HostSettings>::TryMake(allocator_, allocator_, shellSettings_->Names());
    if (!made) {
        Log::Error(LogEditorFramework, "The Tryout settings could not be made ({Error})",
                   ErrorCodeName(made.Error()));
        return false;
    }

    bool booted = false;
    {
        // 시작 완료의 게시가 묶음 없는 셸 스레드를 Tryout 문맥에 묶지 않게 셸 snapshot에 묶어 둔다
        // (39.3절 4 세부 2).
        const cvar::SnapshotBinding keepShell{shellSettings_->Acquire()};
        booted = boot_.boot(*made.Value(), assignments, boot_.state);
    }

    if (!booted) {
        return false;
    }

    settings_ = Move(made.Value());
    return true;
}

void ShellTryoutSettings::Release() noexcept {
    settings_.Reset();
}

config::ConfigContext* ShellTryoutSettings::Context() const noexcept {
    return settings_ ? &settings_->Context() : nullptr;
}

} // namespace rocks::editor
