#pragma once

#include "../Bulk/BakeBulkReader.h"
#include "ExtractGame.h"
#include "ExtractJobKind.h"
#include "ExtractLaneStats.h"

#include <Core/CancelToken.h>
#include <Core/Delegate.h>
#include <Core/Result.h>
#include <Core/Traits.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <Platform/Sync.h>

namespace rocks::bake_extract {

// 추출이 World와 에디터 패키지를 만지는 창구다(Docs/Design/Ignis 14.20.9절 IG-V6a). 추출 코드는
// 하나이고, 어느 스레드에서 도는지는 창구만 안다.
// - 바로 하기: 게임 스레드에서 추출한다. Run은 일을 그 자리에서 한다.
// - 맡기기: 추출이 뒤 스레드에서 돈다. Run은 일을 맡기고 끝날 때까지 기다린다. 게임 스레드는
//   프레임마다 Serve로 맡은 일을 한다.
//
// 추출 스레드는 기다리는 동안 자기 상태를 만지지 않으므로, 일은 추출의 상태를 그대로 읽고 써도
// 된다. 일 안에서는 Run을 다시 부르거나 worker에 일을 나누지 않는다.
//
// 예:
//   추출:        auto read = lane.Run(ExtractJobKind::ReadMesh, [&](ExtractGame& game) noexcept {
//                    return ReadMesh(game, mesh);
//                });
//   게임 스레드: (void)lane.Serve(8'000'000);
class ROCKS_IGNIS_API ExtractGameLane final : public bake_bulk::BakeBulkReader {
public:
    using ClockFunction = uint64 (*)() noexcept;

    // 바로 하는 창구다.
    ExtractGameLane(World& world, EditorPackageSet& packages) noexcept;

    // 맡기는 창구다. 닫을 때 stop을 취소한다. 추출에는 stop의 token을 준다. 창구를 쓰지 않는
    // 표면과 하늘 계산이 그것으로 멈춘다. now는 Serve의 예산을 재는 시계다(시험이 바꾼다).
    ExtractGameLane(World& world, EditorPackageSet& packages, CancelSource stop,
                    ClockFunction now = &platform::MonotonicNanoseconds) noexcept;
    ~ExtractGameLane();
    ExtractGameLane(const ExtractGameLane&) = delete;
    ExtractGameLane& operator=(const ExtractGameLane&) = delete;

    // work(ExtractGame&) → Result<void>를 게임 스레드에서 하고 그 결과를 돌려준다. 창구가 닫혔으면
    // Cancelled다. 그때 work는 하지 않았거나 결과를 버린 것이다.
    template <typename Work>
    Result<void> Run(ExtractJobKind kind, Work&& work) noexcept {
        Job job;
        job.kind = kind;
        job.count = 1;
        job.context = const_cast<void*>(static_cast<const void*>(&work));
        job.run = [](void* context, ExtractGame& game, usize) noexcept -> Result<void> {
            return (*static_cast<RemoveReferenceT<Work>*>(context))(game);
        };
        return RunJob(job);
    }

    // work(ExtractGame&, 번호) → Result<void>를 [0, count) 순서대로 한다. 예산이 다하면 다음
    // Serve에서 이어 한다. 그 사이에 패키지가 닫히므로 항목은 앞 항목이 연 것에 기대지 않는다.
    // 오류가 나면 거기서 멈춘다.
    template <typename Work>
    Result<void> RunEach(ExtractJobKind kind, usize count, Work&& work) noexcept {
        if (count == 0) {
            return Result<void>::Success();
        }

        Job job;
        job.kind = kind;
        job.count = count;
        job.context = const_cast<void*>(static_cast<const void*>(&work));
        job.run = [](void* context, ExtractGame& game, usize index) noexcept -> Result<void> {
            return (*static_cast<RemoveReferenceT<Work>*>(context))(game, index);
        };
        return RunJob(job);
    }

    // bulk를 파일에서 읽는다. 추출이 도는 스레드와 그 worker가 부르고, 게임 스레드로 가지 않는다.
    // 창구가 닫혔으면 Cancelled다. 그 밖의 오류는 ReadBakeBulk와 같다.
    Result<void> Read(const bake_bulk::BakeBulk& bulk, Array<uint8>& out) noexcept override;

    // 맡기는 창구가 Serve를 받을 수 있게 한다. 추출 스레드를 띄우기 전에 한 번 부른다. 패키지
    // 집합이 파일을 옮기기 전에 이 창구를 닫고, 읽던 파일이 닫히기를 기다린다. 오류: 할당 실패.
    Result<void> Open() noexcept;

    // 맡은 일을 한다(게임 스레드). 일이 있으면 항목 하나는 꼭 하고, budgetNanoseconds가 남은 동안
    // 이어 한다. 다음 일이 바로 오지 않으면 돌아간다. 이번에 연 패키지는 돌아가기 전에 닫는다.
    // 프레임 사이에 열어 두면 사용자가 그동안 연 편집 창의 패키지까지 닫게 된다.
    // 오류: 할당 실패, 패키지를 닫지 못함. 이때 창구도 닫는다.
    Result<void> Serve(uint64 budgetNanoseconds) noexcept;

    // 기다리는 일이 있는지다.
    bool HasWork() const noexcept {
        return hasWork_.Load<platform::MemoryOrder::Acquire>();
    }

    // 창구를 닫고 stop을 취소한다. 기다리던 Run과 그 뒤의 Run은 Cancelled다. 하던 일 안에서
    // 불러도 된다(패키지를 여는 일이 편집 알림을 낼 수 있다). 추출 스레드를 기다리기 전에 꼭
    // 부른다. 여러 번 불러도 된다.
    void Close() noexcept;

    bool IsClosed() const noexcept;

    // 게임 스레드에서 읽는다. 맡기는 창구만 센다.
    const ExtractLaneStats& Stats() const noexcept {
        return stats_;
    }

private:
    // 맡긴 일 하나다. 부른 쪽의 스택에 있다.
    struct Job {
        ExtractJobKind kind = ExtractJobKind::Setup;
        usize count = 0;
        // 다음에 할 번호다.
        usize next = 0;
        void* context = nullptr;
        Result<void> (*run)(void* context, ExtractGame& game, usize index) noexcept = nullptr;
        Result<void> result = Result<void>::Success();
        bool isDone = false;
    };

    // 창구를 닫고 하던 파일 읽기가 끝나기를 기다린다.
    void StopReading() noexcept;
    Result<void> RunJob(Job& job) noexcept;
    // 바로 하기다.
    Result<void> RunHere(Job& job) noexcept;
    // 할 일을 집는다. 없거나 닫혔으면 null이다.
    Job* Take() noexcept;
    // deadline까지 job의 항목을 한다. 적어도 하나는 한다.
    void RunItems(Job& job, uint64 deadline) noexcept;
    // 집은 일을 내려놓는다. 다 했으면 기다리는 Run을 깨운다.
    void Put(Job& job) noexcept;
    // 다음 일을 잠깐 기다린다. 오지 않으면 거짓이다.
    bool WaitForWork(uint64 deadline) const noexcept;
    void Record(ExtractJobKind kind, uint64 nanoseconds, uint64 openNanoseconds) noexcept;

    World& world_;
    EditorPackageSet& packages_;
    const bool isDeferred_;
    CancelSource stop_;
    ClockFunction now_;
    ExtractLaneStats stats_;
    // 패키지 집합에 건 StopReading이다(Open).
    DelegateHandle readStop_;
    // 바로 하는 창구가 일을 하는 중이다(일 안의 Run을 잡는다).
    bool isRunningHere_ = false;

    // 아래 넷을 지킨다. hasWork_는 job_이 있는지의 사본이라 잠금 없이 읽는다.
    mutable platform::Mutex mutex_;
    platform::ConditionVariable changed_;
    Job* job_ = nullptr;
    // 게임 스레드가 job_을 하고 있다. 그동안은 닫혀도 Run이 돌아가지 않는다.
    bool isServing_ = false;
    bool isClosed_ = false;
    // 파일을 읽고 있는 스레드 수다.
    uint32 readers_ = 0;
    platform::Atomic<bool> hasWork_{false};
};

// 앞의 일이 적어 둔 물체를 뒤의 일에서 읽지 못한 오류다. 그 사이에 물체가 사라졌으면 NotReady다.
// 남은 물체만으로는 어느 때의 장면도 아니므로, 부른 쪽이 처음부터 다시 읽는다.
constexpr ErrorCode ListedObjectError(ErrorCode error) noexcept {
    return error == ErrorCode::StaleHandle || error == ErrorCode::Destroyed ? ErrorCode::NotReady
                                                                            : error;
}

} // namespace rocks::bake_extract
