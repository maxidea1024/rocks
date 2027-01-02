#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <Platform/Sync.h>
#include <RenderBase/PipelinePrewarmSettings.h>
#include <RenderBase/PipelinePriority.h>

namespace rocks::render {

class PipelineCache;
class RemovedPipelines;
struct PipelineCacheEntry;

// 파이프라인을 작업 스레드에서 미리 만드는 큐다(Docs/Design/PipelinePrewarm 5.3절, UE PSO precache
// 대응). 처음 그리는 물체가 드라이버 컴파일을 기다리느라 프레임이 끊기는 것을 막는다.
//
// 장치마다 하나이고 EngineRenderResources가 갖는다. 여러 PipelineCache가 만들 때 이것을 받아 함께
// 쓰며, 요청은 캐시에 한다. 캐시들은 이 객체보다 먼저 사라져야 한다.
//
// 스레드는 첫 요청 때 띄운다. 요청이 없는 프로그램에는 스레드도 없다. 드라이버를 부르는 동안만
// 낮은 우선순위로 돌아 게임과 렌더 lane을 밀어내지 않고, 렌더 lane이 기다리기 시작하면 보통으로
// 올린다.
//
// 장치가 여러 스레드의 컴파일을 잘 받을 때만(graphics::PipelineCompileMode::Concurrent) 요청을
// 받는다.
//
// 사용 예:
//   auto compiler = resources.Compiler();
//   render::PipelineCache cache(allocator, device, compiler.Value());
//   auto ticket = cache.Request(request, render::PipelinePriority::Required);
//   ...
//   if (compiler.Value()->PendingRequired() == 0) { HideLoadingScreen(); }
class ROCKS_RENDERBASE_API PipelineCompiler final {
public:
    // 스레드 수의 가장 큰 값이다(PipelinePrewarmSettings::threads).
    static constexpr uint32 MaxThreads = 64;

    PipelineCompiler(Allocator& allocator, graphics::Device& device) noexcept;
    // Close를 부른다. 이것을 쓰는 캐시가 남아 있으면 안 된다.
    ~PipelineCompiler() noexcept;
    PipelineCompiler(const PipelineCompiler&) = delete;
    PipelineCompiler& operator=(const PipelineCompiler&) = delete;

    // 설정을 바꾼다. 렌더 lane이 프레임마다 불러도 된다. retryFailed가 거짓에서 참으로 바뀌면 이
    // 컴파일러를 쓰는 모든 캐시의 실패를 지운다.
    void ApplySettings(const PipelinePrewarmSettings& settings) noexcept;

    // 더 받지 않는다. 기다리던 요청은 만들지 않고 지우고(그 번호는 Missing이 된다), 만드는 중인
    // 것이 끝나기를 기다려 스레드를 거둔다. 드라이버 호출은 멈출 수 없어 컴파일 하나만큼 걸릴 수
    // 있다. 다시 열지 않는다. 두 번 불러도 된다.
    void Close() noexcept;

    // 아직 끝나지 않은 Required 요청의 수다. 0이 되면 지금 필요한 것은 모두 준비되었다. 잠금을 잡지
    // 않으므로 아무 스레드에서나 프레임마다 불러도 된다.
    uint32 PendingRequired() const noexcept;

    // 차례를 기다리는 요청의 수다(만드는 중인 것은 세지 않는다).
    usize QueuedCount() const noexcept;

    // 아직 끝나지 않은 요청의 수다(기다리는 것과 스레드가 만드는 중인 것). 로딩 화면이 미리
    // 만들기를 모두 기다리려면 이것이 0이 될 때까지 기다린다. 아무 스레드에서나 부른다.
    usize UnfinishedCount() const noexcept;

    // 띄운 스레드의 수다. 첫 요청 전에는 0이다.
    uint32 ThreadCount() const noexcept;

private:
    friend class PipelineCache;

    struct Worker;

    // 차례 하나의 목록이다. 항목이 앞뒤를 가리킨다.
    struct Queue {
        PipelineCacheEntry* first = nullptr;
        PipelineCacheEntry* last = nullptr;
    };

    // 요청을 받을 수 있게 한다. 처음이면 스레드를 띄운다. 장치가 맞지 않거나 설정이 꺼졌으면
    // Unsupported, 닫혔으면 Destroyed다. 캐시의 잠금 밖에서 부른다.
    Result<void> Prepare() noexcept;
    void StartThreads(uint32 wanted) noexcept;
    void Run(Worker& worker) noexcept;

    // 아래는 모두 gate_를 쥐고 부른다.
    void AttachLocked(PipelineCache& cache) noexcept;
    void DetachLocked(PipelineCache& cache) noexcept;
    // 큐의 끝에 넣고 스레드 하나를 깨운다.
    void EnqueueLocked(PipelineCacheEntry& entry, PipelinePriority priority) noexcept;
    void UnlinkLocked(PipelineCacheEntry& entry) noexcept;
    // 기다리는 항목을 더 급한 차례로 옮긴다. 덜 급하면 그대로다.
    void RaiseLocked(PipelineCacheEntry& entry, PipelinePriority priority) noexcept;
    // PendingRequired에 넣거나 뺀다.
    void MarkRequiredLocked(PipelineCacheEntry& entry, bool required) noexcept;
    // 가장 먼저 만들 항목이다(없으면 null). 큐에서 빼지 않는다.
    PipelineCacheEntry* NextLocked() const noexcept;
    // 가장 먼저 만들 수 있는 항목이다(없으면 null). 회수된 집합의 요청은 건너뛴다. 캐시가 새
    // 집합으로 바꿔 쥐거나 지울 때까지 제 차례에 그대로 둔다.
    PipelineCacheEntry* NextReadyLocked() const noexcept;
    // 닫고 큐를 비운다. 스레드는 거두지 않는다.
    void StopLocked(RemovedPipelines& removed) noexcept;

    Allocator& allocator_;
    graphics::Device& device_;
    const bool supported_;
    // 스레드를 띄우고 거두는 일을 차례로 한다. gate_보다 먼저 잡는다.
    platform::Mutex startGate_;
    bool started_ = false;
    // 드라이버를 부르는 동안 우선순위를 내려도 되는가다(다시 올릴 수 있는 OS).
    bool lowersPriority_ = false;
    Array<UniquePtr<Worker>> workers_;

    // 이 컴파일러를 쓰는 캐시가 모두 함께 쓰는 잠금이다. 큐에서 꺼내기와 상태 바꾸기가 한 번에
    // 되어야 캐시가 사라지는 틈이 없다.
    mutable platform::Mutex gate_;
    platform::ConditionVariable available_;
    Queue queues_[PipelinePriorityCount];
    PipelineCache* caches_ = nullptr;
    PipelinePrewarmSettings settings_;
    usize queued_ = 0;
    // 스레드가 드라이버를 부르는 중인 요청의 수다.
    usize compiling_ = 0;
    bool closed_ = false;
    platform::Atomic<uint32> pendingRequired_;
    platform::Atomic<uint32> threadCount_;
};

} // namespace rocks::render
