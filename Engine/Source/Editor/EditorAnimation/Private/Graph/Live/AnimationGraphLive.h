#pragma once

#include "AnimationGraphLiveBlends.h"
#include "AnimationGraphLiveFrame.h"
#include "AnimationGraphLiveNames.h"
#include "AnimationGraphLivePlan.h"
#include "AnimationGraphLiveTaken.h"
#include "AnimationGraphLiveValues.h"
#include "AnimationGraphMaps.h"
#include "AnimationGraphTracedPlace.h"

#include <AnimationGraph/Trace/AnimationGraphTrace.h>
#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <GraphView/GraphViewModelListener.h>
#include <WorldIntegration/Components/SkeletalMeshGraphRole.h>

namespace rocks {

class AnimationGraphCatalog;
class SkeletalMeshComponent;

} // namespace rocks

namespace rocks::editor {

class GraphViewModel;

// 그래프 창이 보고 있는 캐릭터의 실행 상태다(Docs/Design/AnimationGraph 26.2절). 모은 자료는 다음
// Update가 화면의 값으로 바꾼다. 배치한 뒤에 노드의 글을 바꾸지 않기 위해서다. 캔버스는
// AnimationGraphLiveCanvas가 잇는다. UI 스레드 전용이다.
//
// 사용 예(창):
//   (void)live.Start(model, catalog);
//   preview.SetAfterDrive(... live.Take(mesh, SkeletalMeshGraphRole::Main); ...);
//   ... 프레임마다: 검사가 성공했으면 live.Maps().Add(checker.Map()), 그다음 live.Update();
//   live.Stop();   // 모델을 놓기 전
class AnimationGraphLive final : private GraphViewModelListener {
public:
    // 상태 노드의 번호다. state는 상태 기계 안의 것이다.
    struct State {
        uint32 machine = 0;
        uint32 state = 0;
    };

    explicit AnimationGraphLive(Allocator& allocator) noexcept;
    ~AnimationGraphLive() noexcept;

    AnimationGraphLive(const AnimationGraphLive&) = delete;
    AnimationGraphLive& operator=(const AnimationGraphLive&) = delete;

    // 문서를 구독한다. catalog는 Stop까지 산다. 오류: model이 null InvalidArgument, 두 번
    // AlreadyExists, 할당 실패.
    Result<void> Start(const SharedPtr<GraphViewModel>& model,
                       const AnimationGraphCatalog& catalog) noexcept;
    // 문서를 놓고 값을 모두 지운다. 여러 번 불러도 된다.
    void Stop() noexcept;

    // 볼 대상이 있는지다. 처음에는 있다. 없으면 Take를 무시하고 다음 Update가 표시를 지운다.
    bool HasTarget() const noexcept {
        return hasTarget_;
    }

    // 볼 대상을 바꿨다. 앞 대상의 표시를 모두 지운다.
    void ChangeTarget(bool hasTarget) noexcept;

    // 프로그램의 대응표들이다. 창이 검사하고 적용할 때 넣는다.
    AnimationGraphMaps& Maps() noexcept {
        return maps_;
    }

    const AnimationGraphMaps& Maps() const noexcept {
        return maps_;
    }

    // mesh의 role 그래프들 가운데 place의 것의 상태를 옮겨 적는다. 캐릭터가 진행할 때마다 부른다.
    // 읽을 수 없거나 그 자리에 창의 그래프가 없으면 다음 Update가 표시를 지운다. 돌지 않는
    // 것(NotReady)이 아닌 오류는 바뀔 때 한 번 로그를 남긴다. 방금 본 그래프를 돌려준다.
    AnimationGraphLiveTaken Take(const SkeletalMeshComponent& mesh, SkeletalMeshGraphRole role,
                                 const AnimationGraphTracedPlace& place = {}) noexcept;
    // 옮겨 적은 것을 화면의 값으로 바꾼다. 캔버스를 배치하기 전에 프레임마다 부른다.
    void Update() noexcept;
    bool NeedsUpdate() const noexcept;
    // 도는 그래프를 조작했다. 다음 Take의 자료가 앞의 것과 같아도 Update가 화면에 넣는다.
    void ExpectChange() noexcept {
        expectsChange_ = true;
    }

    // 지금까지 Take한 수다.
    uint64 TakeCount() const noexcept {
        return takeCount_;
    }

    // 화면에 보이는 자료를 몇째 Take가 모았는지다. 조작한 뒤의 자료인지는 조작한 때의
    // TakeCount보다 큰지로 안다.
    uint64 ShownTake() const noexcept {
        return shownTake_;
    }

    // 노드와 선의 값이 바뀔 때마다 커진다. 1부터다.
    uint64 Revision() const noexcept {
        return revision_;
    }

    // Update가 일을 할 때마다 커진다. 1부터다. 재생 위치처럼 노드의 활동에 없는 값이 바뀐 것도
    // 안다.
    uint64 FrameRevision() const noexcept {
        return frameRevision_;
    }

    // 문서를 프로그램과 다시 맞출 때마다 커진다. 1부터다.
    uint64 PlanRevision() const noexcept {
        return planRevision_;
    }

    const AnimationGraphLiveValues& Values() const noexcept {
        return values_;
    }

    // 화면에 보이는 자료다. IsShowing이 거짓이면 문서의 노드와 이을 수 없다.
    const AnimationGraphLiveFrame& Shown() const noexcept {
        return shown_;
    }

    // 도는 상태를 노드에 보이고 있는지다. 도는 그래프가 없거나, 그 표가 없으면 거짓이다.
    bool IsShowing() const noexcept {
        return isShowing_;
    }

    // 보이는 프로그램의 표다. IsShowing이 거짓이면 null이다. 다음 Maps의 변경까지 유효하다.
    const AnimationGraphSourceMap* ShownMap() const noexcept;
    // 보이는 프로그램에서 node의 pose 번호다. 보이지 않거나 자세를 내는 노드가 아니면 없다.
    Optional<uint32> FindPose(Guid node) const noexcept;
    // node가 재생하는 것이다(Shown의 playbacks). 돌지 않거나 재생하지 않으면 null이다.
    const AnimationGraphLiveFrame::Playback* FindPlayback(Guid node) const noexcept;
    // 상태 노드의 번호다. 분기점과 표에 없는 상태면 없다.
    Optional<State> FindState(Guid node) const noexcept;
    // node가 쓰는 블렌드다. 돌지 않는 노드의 것도 안다. 보이지 않거나 블렌드를 쓰지 않으면
    // null이다.
    SharedPtr<AnimationGraphLiveBlend> FindBlend(Guid node) const noexcept;

    const SharedPtr<GraphViewModel>& Model() const noexcept {
        return model_;
    }

    // Start와 Stop 사이에만 있다.
    const AnimationGraphCatalog* Catalog() const noexcept {
        return catalog_;
    }

private:
    void OnModelChanged(const nodegraph::GraphChangeBatch& batch, bool own) noexcept override;
    void OnModelClosed() noexcept override;

    // 도는 프로그램에 맞는 표로 준비물을 맞춘다. 표가 없거나 문서를 아직 읽을 수 없으면 거짓이다.
    bool Prepare() noexcept;
    void ClearValues() noexcept;

    SharedPtr<GraphViewModel> model_;
    const AnimationGraphCatalog* catalog_ = nullptr;
    AnimationGraphMaps maps_;
    AnimationGraphLiveNames names_;
    AnimationGraphLiveBlends blends_;
    AnimationGraphLivePlan plan_;
    AnimationGraphLiveValues values_;
    AnimationGraphTrace trace_;
    // 화면의 것과 다음 Update가 보일 것이다. 배열을 다시 쓰려고 둘을 바꿔 쓴다.
    AnimationGraphLiveFrame shown_;
    AnimationGraphLiveFrame pending_;
    uint64 revision_ = 1;
    uint64 frameRevision_ = 1;
    uint64 planRevision_ = 1;
    uint64 takeCount_ = 0;
    uint64 shownTake_ = 0;
    // 준비물을 만든 표의 번호다. 만든 적이 없으면 0이다.
    uint64 planned_ = 0;
    // 마지막 Update가 본 표의 번호다. 뒤에 넣은 표가 도는 프로그램의 것일 수 있다.
    uint64 seenMap_ = 0;
    // 같은 오류를 프레임마다 남기지 않으려고 마지막 것을 둔다.
    ErrorCode takeError_ = ErrorCode::None;
    ErrorCode readError_ = ErrorCode::None;
    ErrorCode valuesError_ = ErrorCode::None;
    bool hasTarget_ = true;
    bool isShowing_ = false;
    bool hasPending_ = false;
    bool expectsChange_ = false;
    // 기다리는 자료가 화면의 것과 같아도 넣는다.
    bool isForced_ = false;
    // 준비물을 만든 뒤 문서의 내용이 바뀌었다.
    bool isPlanStale_ = false;
    // 마지막 Update 뒤에 문서가 바뀌거나 닫혔다. 맞는 표가 없는 동안에는 준비물이 낡은 채 남는다.
    bool isDocumentTouched_ = false;
    bool isModelClosed_ = false;
};

} // namespace rocks::editor
