#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundGraphLiveUpdater.h"

#include "SoundGraphEditorChecker.h"
#include "SoundPreviewPlayer.h"

#include <GraphView/GraphSessionModel.h>

// 재생 중인 그래프에 편집을 반영한다(Docs/Design/AudioSystem 3.60b.3절).
namespace rocks::editor {

SoundGraphLiveUpdater::~SoundGraphLiveUpdater() noexcept {
    Stop();
}

Result<void> SoundGraphLiveUpdater::Start(const SoundGraphLiveUpdaterArgs& args) noexcept {
    if (args.player == nullptr || args.checker == nullptr || !args.model || args.asset.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (started_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (auto listening = args.model->AddListener(*this); !listening) {
        return listening;
    }

    args_ = args;
    patchRevision_ = args.checker->PatchRevision();
    started_ = true;
    return Result<void>::Success();
}

void SoundGraphLiveUpdater::Stop() noexcept {
    if (!started_) {
        return;
    }

    args_.model->RemoveListener(*this);
    args_ = {};
    started_ = false;
    pending_ = false;
    checkAfterDrag_ = false;
}

void SoundGraphLiveUpdater::OnModelChanged(const nodegraph::GraphChangeBatch&, bool) noexcept {
    // 재생 중이 아니면 반영할 곳이 없다. 다음 재생이 지금 문서를 쓴다.
    pending_ = args_.player->IsPlaying(args_.asset);
}

void SoundGraphLiveUpdater::OnModelClosed() noexcept {
    pending_ = false;
    checkAfterDrag_ = false;
}

void SoundGraphLiveUpdater::Update() noexcept {
    if (!started_ || args_.model->IsClosed()) {
        return;
    }

    if (const uint64 revision = args_.checker->PatchRevision(); revision != patchRevision_) {
        patchRevision_ = revision;
        pending_ = true;
    }

    const bool dragging = args_.model->InteractionOwner() != nullptr;
    if (checkAfterDrag_ && !dragging) {
        checkAfterDrag_ = false;
        pending_ = true;
    }

    if (!pending_) {
        return;
    }

    if (!args_.player->IsPlaying(args_.asset)) {
        pending_ = false;
        checkAfterDrag_ = false;
        return;
    }

    // 오류는 노드 마커가 보인다. 고치는 편집이 다시 건다.
    if (!dragging && args_.checker->State() == SoundGraphCheckState::Errors) {
        pending_ = false;
        return;
    }

    switch (args_.player->UpdateGraph(args_.asset, args_.checker->Patches(), !dragging)) {
    case SoundPreviewUpdate::Waiting:
        return;
    case SoundPreviewUpdate::Errors:
        // 끌기를 놓을 때는 통지가 없을 수 있다. 끄는 동안 프레임마다 다시 컴파일하지는 않는다.
        pending_ = false;
        checkAfterDrag_ = dragging;
        return;
    case SoundPreviewUpdate::NotPlaying:
    case SoundPreviewUpdate::Unchanged:
    case SoundPreviewUpdate::Applied:
    case SoundPreviewUpdate::Restarted:
    case SoundPreviewUpdate::Failed:
        pending_ = false;
        return;
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
