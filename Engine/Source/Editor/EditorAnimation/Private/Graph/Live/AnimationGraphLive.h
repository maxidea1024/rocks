#pragma once

#include "AnimationGraphLiveFrame.h"
#include "AnimationGraphLiveNames.h"
#include "AnimationGraphLivePlan.h"
#include "AnimationGraphLiveValues.h"
#include "AnimationGraphMaps.h"

#include <AnimationGraph/Trace/AnimationGraphTrace.h>
#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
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

    // 프로그램의 대응표들이다. 창이 검사하고 적용할 때 넣는다.
    AnimationGraphMaps& Maps() noexcept {
        return maps_;
    }

    const AnimationGraphMaps& Maps() const noexcept {
        return maps_;
    }

    // mesh의 role 그래프의 상태를 옮겨 적는다. 캐릭터가 진행할 때마다 부른다. 읽을 수 없으면 다음
    // Update가 표시를 지운다. 돌지 않는 것(NotReady)이 아닌 오류는 바뀔 때 한 번 로그를 남긴다.
    void Take(const SkeletalMeshComponent& mesh, SkeletalMeshGraphRole role) noexcept;
    // 옮겨 적은 것을 화면의 값으로 바꾼다. 캔버스를 배치하기 전에 프레임마다 부른다.
    void Update() noexcept;
    bool NeedsUpdate() const noexcept;

    // 노드와 선의 값이 바뀔 때마다 커진다. 1부터다.
    uint64 Revision() const noexcept {
        return revision_;
    }

    const AnimationGraphLiveValues& Values() const noexcept {
        return values_;
    }

    // 화면에 보이는 자료다.
    const AnimationGraphLiveFrame& Shown() const noexcept {
        return shown_;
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
    AnimationGraphLivePlan plan_;
    AnimationGraphLiveValues values_;
    AnimationGraphTrace trace_;
    // 화면의 것과 다음 Update가 보일 것이다. 배열을 다시 쓰려고 둘을 바꿔 쓴다.
    AnimationGraphLiveFrame shown_;
    AnimationGraphLiveFrame pending_;
    uint64 revision_ = 1;
    // 준비물을 만든 표의 번호다. 만든 적이 없으면 0이다.
    uint64 planned_ = 0;
    // 마지막 Update가 본 표의 번호다. 뒤에 넣은 표가 도는 프로그램의 것일 수 있다.
    uint64 seenMap_ = 0;
    // 같은 오류를 프레임마다 남기지 않으려고 마지막 것을 둔다.
    ErrorCode takeError_ = ErrorCode::None;
    ErrorCode readError_ = ErrorCode::None;
    ErrorCode valuesError_ = ErrorCode::None;
    bool hasPending_ = false;
    // 준비물을 만든 뒤 문서의 내용이 바뀌었다.
    bool isPlanStale_ = false;
    // 마지막 Update 뒤에 문서가 바뀌거나 닫혔다. 맞는 표가 없는 동안에는 준비물이 낡은 채 남는다.
    bool isDocumentTouched_ = false;
    bool isModelClosed_ = false;
};

} // namespace rocks::editor
