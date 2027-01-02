#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <DynamicMesh/DynamicMesh.h>
#include <MeshOperations/MeshOperation.h>

namespace rocks {

class WorkerScheduler;

} // namespace rocks

namespace rocks::editor {

// 메시 전체를 고치는 계산을 작업 스레드에서 돌리고 마지막 것의 결과만 준다(Docs/Design/MeshModeling
// 2.6절 — UE UMeshOpPreviewWithBackgroundCompute). 도구가 하나를 갖는다.
//
// 사용 예:
//   void OnSettingsChanged() noexcept override {
//       (void)compute_.Start(*workers_, Move(operation), original_);   // 돌던 것은 그만두게 한다
//   }
//   void Tick(double) noexcept override {
//       DynamicMesh result(allocator_);
//       switch (compute_.Poll(result)) {
//           case MeshToolCompute::PollResult::Ready: ...result를 미리 보인다...
//           case MeshToolCompute::PollResult::Failed: ...compute_.LastError()를 알린다...
//       }
//   }
//   bool NeedsTick() const noexcept override { return compute_.IsRunning(); }
//
// 수명: scheduler보다 먼저 Stop하거나 부순다. 만든 스레드에서만 부르고, 그 스레드는 scheduler의
// 작업 스레드가 아니어야 한다.
class ROCKS_MESHMODELINGTOOLS_API MeshToolCompute {
public:
    enum class PollResult : uint8 {
        // 도는 계산이 없거나 아직 끝나지 않았다.
        None,
        // 결과를 줬다.
        Ready,
        // 계산이 실패했다(LastError).
        Failed
    };

    // allocator는 여러 스레드가 함께 쓸 수 있어야 한다.
    explicit MeshToolCompute(Allocator& allocator) noexcept;
    ~MeshToolCompute() noexcept;

    MeshToolCompute(const MeshToolCompute&) = delete;
    MeshToolCompute& operator=(const MeshToolCompute&) = delete;

    // input의 사본을 operation으로 고치기 시작한다. 사본은 작업 스레드가 뜨므로 input은 Stop이나
    // 소멸까지 살아 있고 바뀌지 않아야 한다. 돌던 계산은 기다리지 않고 그만두게 하며 그 결과는
    // 버린다. 오류: 빈 operation InvalidArgument, 할당 실패, WorkerScheduler::Submit의 오류(이때도
    // 앞 계산은 그만둔 뒤라 도는 계산이 없다).
    Result<void> Start(WorkerScheduler& scheduler, UniquePtr<MeshOperation>&& operation,
                       const DynamicMesh& input) noexcept;
    // 도는 계산을 기다리지 않고 그만두게 한다. 결과는 오지 않는다.
    void Cancel() noexcept;
    // Cancel하고 모두 끝날 때까지 기다린다. 돌아오면 input을 바꾸거나 부숴도 된다.
    void Stop() noexcept;

    // 결과를 기다리는 계산이 있는가다.
    bool IsRunning() const noexcept {
        return current_ != nullptr;
    }
    // 끝난 결과를 한 번 받는다(Tick에서 부른다). Ready일 때만 result를 바꾼다.
    PollResult Poll(DynamicMesh& result) noexcept;
    // 마지막 Failed의 까닭이다.
    ErrorCode LastError() const noexcept {
        return lastError_;
    }

private:
    struct Job;

    // 끝난 옛 계산을 놓는다.
    void DropFinished() noexcept;

    Allocator& allocator_;
    UniquePtr<Job> current_;
    // 그만두게 했지만 아직 도는 계산이다.
    Array<UniquePtr<Job>> retired_;
    ErrorCode lastError_ = ErrorCode::None;
};

} // namespace rocks::editor
