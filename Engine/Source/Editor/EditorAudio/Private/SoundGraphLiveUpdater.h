#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <GraphView/GraphViewModelListener.h>
#include <Object/AssetId.h>

namespace rocks::editor {

class GraphSessionModel;
class SoundGraphEditorChecker;
class SoundPreviewPlayer;

// 창의 재료다. 포인터가 가리키는 것은 Stop까지 산다.
struct SoundGraphLiveUpdaterArgs {
    SoundPreviewPlayer* player = nullptr;
    SoundGraphEditorChecker* checker = nullptr;
    SharedPtr<GraphSessionModel> model;
    AssetId asset{};
};

// 그래프 창의 편집을 재생 중인 미리듣기에 반영한다(Docs/Design/AudioSystem 3.60b.3절). 문서나
// 부르는 Patch가 바뀌면 다음 프레임에 재생기가 그래프를 바꾼다. 끄는 중인 값도 반영한다.
//
// 사용 예(창):
//   (void)live->Start({.player = player, .checker = &checker, .model = model, .asset = asset});
//   checker.Update();
//   live->Update();      // 프레임마다, 자동 검사 뒤에
//   live->Stop();        // checker보다 먼저
//
// UI 스레드 전용이다.
class SoundGraphLiveUpdater final : private GraphViewModelListener {
public:
    SoundGraphLiveUpdater() noexcept = default;
    ~SoundGraphLiveUpdater() noexcept;

    SoundGraphLiveUpdater(const SoundGraphLiveUpdater&) = delete;
    SoundGraphLiveUpdater& operator=(const SoundGraphLiveUpdater&) = delete;

    // 오류: 재료가 모자람 InvalidArgument, 두 번 AlreadyExists, 할당 실패.
    Result<void> Start(const SoundGraphLiveUpdaterArgs& args) noexcept;
    void Stop() noexcept;

    // 밀린 편집을 반영한다. 이 에셋이 재생 중이 아니면 버린다. 다음 재생이 지금 문서를 쓴다.
    void Update() noexcept;

    // 반영할 편집이 남았는지다.
    bool IsPending() const noexcept {
        return pending_ || checkAfterDrag_;
    }

private:
    void OnModelChanged(const nodegraph::GraphChangeBatch& batch, bool own) noexcept override;
    void OnModelClosed() noexcept override;

    SoundGraphLiveUpdaterArgs args_{};
    // 마지막으로 본 Patch 사본의 번호다.
    uint64 patchRevision_ = 0;
    bool started_ = false;
    bool pending_ = false;
    // 끄는 중에 오류를 봤다. 놓은 뒤 한 번 더 본다.
    bool checkAfterDrag_ = false;
};

} // namespace rocks::editor
