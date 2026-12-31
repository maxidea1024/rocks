#pragma once

#include "../Live/AnimationGraphLiveTaken.h"
#include "AnimationGraphPoseReader.h"
#include "AnimationGraphPoseWatches.h"
#include "AnimationGraphPoseWatchNames.h"
#include "AnimationGraphPoseWatchState.h"

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <GraphView/GraphViewModelListener.h>
#include <WorldIntegration/Components/SkeletalMeshGraphRole.h>

namespace rocks {

class AnimationGraphCatalog;
class NamePool;
class SkeletalMeshComponent;

} // namespace rocks

namespace rocks::editor {

class AnimationGraphLive;
class AnimationGraphLiveControl;
class AnimationGraphPreferences;
class GraphViewModel;
struct GraphActiveCanvas;

// 그래프 창의 자세 지켜보기다(Docs/Design/AnimationGraph 28.3절): 지켜보는 노드의 목록, 그 이름,
// 캐릭터에서 옮겨 적은 자세, Watch Selected Nodes. 노드의 눈, Pose Watch 탭, 노드 메뉴가 함께 쓴다.
// 문서를 바꾸지 않는다. 창보다 오래 살 수 있고, Stop 뒤에는 비어 있고 아무 일도 하지 않는다. UI
// 스레드 전용이다.
//
// 사용 예(창):
//   (void)watching->Start({.model = model, .catalog = &catalog, .active = tabs.Active(), ...});
//   ... 고르기가 바뀌면: watching->NoteSelectionChanged();
//   ... 캐릭터를 모으면: watching->Take(mesh, role, live.Take(mesh, role, place));
//   ... 프레임마다, 노드의 표시를 맞추기 전에: watching->Update();
//   watching->Stop();   // 모델과 LiveControl을 놓기 전
class AnimationGraphPoseWatching final : private GraphViewModelListener {
public:
    // 포인터가 가리키는 것은 Stop까지 산다.
    struct Args {
        SharedPtr<GraphViewModel> model{};
        const AnimationGraphCatalog* catalog = nullptr;
        // 문서의 이름 pool이다.
        NamePool* names = nullptr;
        SharedPtr<GraphActiveCanvas> active{};
        AnimationGraphLive* live = nullptr;
        AnimationGraphLiveControl* control = nullptr;
        AnimationGraphPreferences* preferences = nullptr;
    };

    explicit AnimationGraphPoseWatching(Allocator& allocator) noexcept;
    ~AnimationGraphPoseWatching() noexcept;

    AnimationGraphPoseWatching(const AnimationGraphPoseWatching&) = delete;
    AnimationGraphPoseWatching& operator=(const AnimationGraphPoseWatching&) = delete;

    // 한 번만 부른다. 오류: 빠진 재료 InvalidArgument, 두 번 AlreadyExists, 할당 실패.
    Result<void> Start(Args&& args) noexcept;
    // 지켜보는 것을 모두 버린다. 여러 번 불러도 된다.
    void Stop() noexcept;

    // --- 창이 알린다 ---

    // 활성 캔버스나 그 고르기가 바뀌었다. 배치하는 가운데에도 불리므로 적기만 한다.
    void NoteSelectionChanged() noexcept {
        isSelectionStale_ = true;
    }

    // 주 그래프에 보일 에셋의 이름이다. 노드가 쓰는 에셋의 이름도 바뀌었을 수 있어 모든 이름을 다시
    // 읽는다. 할당에 실패하면 Warning을 내고 앞의 이름을 쓴다.
    void SetAssetName(StringView name) noexcept;
    // 볼 대상을 바꿨다. 앞 대상의 자세를 버린다.
    void ChangeTarget(bool hasTarget) noexcept;
    // 실행 상태를 모은 바로 뒤에 부른다. 자세를 옮겨 적고 다음 것을 부탁한다.
    void Take(SkeletalMeshComponent& mesh, SkeletalMeshGraphRole role,
              const AnimationGraphLiveTaken& taken) noexcept;

    // 밀린 것(고르기, 설정, 이름, 새로 켠 것)을 맞춘다.
    void Update() noexcept;
    bool NeedsUpdate() const noexcept;

    // --- 사용자의 조작 ---

    // 활성 캔버스가 보이는 그래프의 node를 지켜볼 수 있는지다.
    bool CanWatch(Guid node) const noexcept;
    // 고른 것 가운데 지켜볼 수 있는 노드가 있는지다.
    bool CanToggleSelected() const noexcept;
    // 고른 노드마다 켜고 끈다(AnimationGraphPoseWatches::Toggle). 볼 수 없는 노드는 그냥 둔다.
    // 실패하면 Warning을 낸다.
    void ToggleSelected() noexcept;
    // 사용자 설정의 Watch Selected Nodes다. 열린 다른 창도 따른다.
    bool FollowsSelection() const noexcept;
    void SetFollowsSelection(bool follows) noexcept;
    void SetVisible(Guid node, bool isVisible) noexcept;
    void SetColor(Guid node, LinearColor color) noexcept;
    void Remove(Span<const Guid> nodes) noexcept;

    // --- 보이기 ---

    const AnimationGraphPoseWatches& Watches() const noexcept {
        return watches_;
    }

    const AnimationGraphPoseWatchNames& Names() const noexcept {
        return names_;
    }

    const AnimationGraphPoseReader& Poses() const noexcept {
        return reader_;
    }

    // 지켜보지 않는 노드면 Waiting이다.
    AnimationGraphPoseWatchState StateOf(Guid node) const noexcept;

private:
    void OnModelChanged(const nodegraph::GraphChangeBatch& batch, bool own) noexcept override;
    void OnModelClosed() noexcept override;

    bool IsStarted() const noexcept {
        return args_.model.Get() != nullptr;
    }

    // 고른 노드 가운데 지켜볼 수 있는 것을 고른 차례로 out에 더한다. 오류: 문서를 읽을 수 없음,
    // 할당 실패.
    Result<void> CollectSelected(Array<Guid>& out) const noexcept;
    // 설정과 고르기를 임시인 것에 맞춘다.
    void SyncSelection() noexcept;
    void SyncNames() noexcept;
    // 새로 켠 것을 대상에 바로 부탁한다.
    void SyncPoses() noexcept;
    void Warn(const Result<void>& result, StringView action) const noexcept;

    Allocator& allocator_;
    Args args_{};
    AnimationGraphPoseWatches watches_;
    AnimationGraphPoseWatchNames names_;
    AnimationGraphPoseReader reader_;
    String assetName_;
    // 이름과 자세를 맞춘 때의 목록의 번호다.
    uint64 namedRevision_ = 0;
    uint64 readRevision_ = 0;
    // 임시인 것을 고르기에 맞춘 때의 설정이다.
    bool followed_ = false;
    bool isSelectionStale_ = false;
    bool areNamesStale_ = false;
    // Take에서 처음 부탁한 것이 있다. 진행하는 가운데의 부탁은 지워지므로 다음 Update에서 다시
    // 그리게 한다.
    bool wantsRedraw_ = false;
};

} // namespace rocks::editor
