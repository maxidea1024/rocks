#pragma once

#include "PlantComputeLane.h"

#include <Core/Hash/ContentHash.h>
#include <Core/Move.h>
#include <Core/Optional.h>

// 편집기 창 하나가 보는 노드를 계산한다(Docs/Design/Foliage 21.4절). 화면을 모른다.
namespace rocks::plant {

enum class PlantSessionState : uint8 {
    // 볼 것이 없다.
    Empty,
    // 쓰는 메시를 불러오는 중이다.
    Loading,
    Computing,
    // 보이는 결과가 지금 문서의 것이다.
    Current,
    // 계산할 수 없다. 보이는 결과는 앞의 것이다.
    Failed,
    // 사용자가 멈췄다. 보이는 결과는 앞의 것이다.
    Stopped
};

// 사용 예(창):
//   PlantGraphSession session(allocator, &scheduler);
//   session.Start(PlantGraphSession::MakePlan::CreateLambda(
//       [&](PlantGraphPlan& plan, Array<PlantGraphProblem>& problems) noexcept {
//           return plan.Build(nodes, objects, access, graph.document, {&shown, 1}, problems,
//                             &meshes, &surfaces);
//       }));
//   session.Invalidate(PlantGraphSession::Change::Dragging);   // 값을 끄는 동안
//   session.Invalidate(PlantGraphSession::Change::Settled);    // 그 밖의 모든 변경
//   if (session.Update()) { Show(*session.Shown()); }          // 프레임마다
//
// 오류로 끝난 계산도 상태와 문제로 알린다.
//
// 스레드: UI 스레드에서만 부른다. 수명은 PlantComputeLane과 같다.
class PlantGraphSession {
public:
    enum class Change : uint8 {
        // 아직 확정하지 않은 값이다. 도는 계산을 마친 뒤 다시 계산한다. 늘 취소하면 끄는 동안
        // 아무것도 보이지 않을 수 있다.
        Dragging,
        // 도는 계산을 취소하고 다시 계산한다.
        Settled
    };

    // 지금 문서로 계획을 만든다. 볼 노드가 없으면 성공하고 계획을 비워 둔다. 오류는
    // PlantGraphPlan::Build와 같다.
    using MakePlan =
        Delegate<Result<void>(PlantGraphPlan& plan, Array<PlantGraphProblem>& problems)>;

    explicit PlantGraphSession(Allocator& allocator, WorkerScheduler* scheduler = nullptr) noexcept
        : allocator_(allocator), lane_(allocator, scheduler), problems_(allocator) {
    }

    // 첫 계산을 다음 Update에 건다. 오류: PlantComputeLane::Start와 같다.
    Result<void> Start(MakePlan&& makePlan, PlantComputeLane::BeforeRun&& beforeRun = {}) noexcept;

    // 도는 계산이 끝나기를 기다린다. 보이던 결과는 남는다. 두 번 불러도 된다.
    void Stop() noexcept;

    // 문서나 볼 노드나 쓰는 에셋이 바뀌었다. 여러 번 불러도 다음 Update에서 한 번 계획을 만든다.
    void Invalidate(Change change) noexcept;

    // 기억한 결과를 버리고 처음부터 계산한다.
    void Regenerate() noexcept;

    // 계산을 멈춘다. 다음 Invalidate까지 다시 계산하지 않는다. 계산하는 중이 아니면 아무 일도 없다.
    void Interrupt() noexcept;

    // 내보내기가 계산하는 스레드와 기억한 결과를 빌린다(PlantComputeLane::Lend와 같다).
    Result<void> Lend(PlantComputeLane::Task&& task) noexcept {
        return lane_.Lend(Move(task));
    }

    bool IsLent() const noexcept {
        return lane_.IsLent();
    }

    // PlantComputeLane::Recall과 같다.
    bool Recall() noexcept {
        return lane_.Recall();
    }

    // 밀린 일을 한다. 보이는 결과가 바뀌었으면 참이다.
    bool Update() noexcept;

    // 다음 프레임에도 Update를 불러야 하는지다.
    bool NeedsUpdate() const noexcept;

    PlantSessionState State() const noexcept {
        return state_;
    }

    // 보이는 결과다. 없으면 null이다. 다음 Update까지 산다.
    const PlantComputeOutcome* Shown() const noexcept {
        return shown_.Get();
    }

    // 보이는 결과의 미리보기 자료다. 없으면 null이다. 화면이 자료를 옮겨 가도 된다.
    PlantPreviewDraft* Draft() noexcept {
        return shown_ ? &shown_->draft : nullptr;
    }

    // 지금 문서의 문제와 경고다.
    Span<const PlantGraphProblem> Problems() const noexcept {
        return problems_.View();
    }

    // 문제나 Error가 바뀌었을 수 있으면 오른다. 화면은 이 값이 다를 때만 다시 적는다.
    uint64 ProblemRevision() const noexcept {
        return problemRevision_;
    }

    // 문제로 나타낼 수 없는 실패(메모리 부족 등)다. 없으면 None이다.
    ErrorCode Error() const noexcept {
        return error_;
    }

private:
    // 끝난 계산을 받는다. 보이는 결과가 바뀌었으면 참이다.
    bool Receive() noexcept;
    void Plan() noexcept;
    void Fail(ErrorCode error) noexcept;

    Allocator& allocator_;
    PlantComputeLane lane_;
    MakePlan makePlan_;
    UniquePtr<PlantComputeOutcome> shown_;
    Array<PlantGraphProblem> problems_;
    // 마지막으로 계산을 맡긴 것의 지문이다. 계산이 끝까지 돌지 않았으면 없다.
    Optional<ContentHash> requested_;
    uint64 job_ = 0;
    uint64 problemRevision_ = 0;
    ErrorCode error_ = ErrorCode::None;
    PlantSessionState state_ = PlantSessionState::Empty;
    bool isStarted_ = false;
    bool isDirty_ = false;
    // 밀린 변경 가운데 확정한 것이 있는지다.
    bool isSettled_ = false;
};

} // namespace rocks::plant
