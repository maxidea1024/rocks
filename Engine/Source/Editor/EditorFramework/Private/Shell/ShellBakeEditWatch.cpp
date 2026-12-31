#include "ShellBakeEditWatch.h"

#include <EditorBackend/AssetEditing/AssetEditing.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Shell/ShellTryoutState.h>

namespace rocks::editor {

namespace ShellBakeEditWatch_cpp {

namespace {

// 다른 오류(시작하지 않음 등)는 편집이 아니다.
bool IsBusy(const Result<void>& idle) noexcept {
    return !idle && idle.Error() == ErrorCode::Busy;
}

} // namespace

} // namespace ShellBakeEditWatch_cpp

void ShellBakeEditWatch::Start() noexcept {
    (void)TakeEdited();
}

bool ShellBakeEditWatch::TakeEdited() noexcept {
    const WorldDocument* document = levels_.Document();
    const uint64 generation = levels_.Generation();
    const uint64 revision = document != nullptr ? document->Revision() : 0;
    const bool isEdited = isNoted_ || generation != generation_ || revision != revision_;
    isNoted_ = false;
    generation_ = generation;
    revision_ = revision;
    return isEdited;
}

bool ShellBakeEditWatch::IsEditing() const noexcept {
    using namespace ShellBakeEditWatch_cpp;
    if (tryout_.IsTryoutInProgress()) {
        return true;
    }

    if (const WorldDocument* document = levels_.Document();
        document != nullptr &&
        (document->OpenDrags() != 0 || IsBusy(document->History().CheckIdle()))) {
        return true;
    }

    return assetEditing_ != nullptr && IsBusy(assetEditing_->CheckIdle());
}

} // namespace rocks::editor
