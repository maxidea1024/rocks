#include "ProjectRebuildToolGate.h"

#include "ShellSparksSave.h"

namespace rocks::editor {

bool ProjectRebuildToolGate::Acquire() noexcept {
    if (save_ == nullptr) {
        return true;
    }

    save_->HoldForRebuild();
    held_ = true;
    waiting_ = !save_->IsToolIdle();
    return !waiting_;
}

bool ProjectRebuildToolGate::TakeReady() noexcept {
    if (!waiting_ || save_ == nullptr || !save_->IsToolIdle()) {
        return false;
    }

    waiting_ = false;
    return true;
}

void ProjectRebuildToolGate::Update(ProjectRebuildPhase phase, bool toolRunning) noexcept {
    const bool settled =
        phase == ProjectRebuildPhase::Prompt || phase == ProjectRebuildPhase::RelaunchFailed;
    if (!settled) {
        return;
    }

    waiting_ = false;
    if (!held_ || toolRunning) {
        return;
    }

    // 남은 표시는 저장 compile의 다음 Tick이 compile한다(b-D7).
    held_ = false;
    if (save_ != nullptr) {
        save_->ReleaseRebuild();
    }
}

} // namespace rocks::editor
