#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Text/StringView.h>
#include <NetBase/NetJobRunner.h>
#include <Platform/Clock.h>

// 한 tick의 네트워크 일이 어디에서 시간을 쓰는지 재는
// 시계다(Docs/Design/GameNetworking 7.33·7.34절).
namespace rocks::net {

// 송수신의 단계다. 차례는 한 tick에 도는 차례다.
enum class NetStage : uint8 {
    ReceiveSocket,  // 소켓에서 꺼냄, 접속 절차, 복호
    ReceiveProcess, // 패킷과 메시지의 처리, 접속자의 시작
    SendPrepare,    // 등록과 해제, 소유와 시점, 자리의 읽기
    SendCapture,    // 바뀐 필드의 양자화
    SendJudge,      // 필터의 답과 거리 판정
    SendApply,      // 들고 남의 반영, 연결의 보낼 것, RPC와 메시지
    SendShare,      // 여러 연결이 함께 쓸 것 만들기
    SendWrite,      // 연결마다의 패킷 쓰기와 봉인
    SendFlush,      // 소켓에 쓰기
    SendFinish,     // 끝난 연결의 정리와 통계 게시
    Count
};

inline constexpr usize NetStageCount = static_cast<usize>(NetStage::Count);

// 지표와 보고에 쓰는 이름이다. NetStage의 차례다.
inline constexpr StringView NetStageNames[] = {
    "receive.socket", "receive.process", "send.prepare", "send.capture", "send.judge",
    "send.apply",     "send.share",      "send.write",   "send.flush",   "send.finish"};
static_assert(sizeof(NetStageNames) / sizeof(NetStageNames[0]) == NetStageCount);

// tick 하나의 값이다.
struct NetStageTimes {
    uint64 elapsedNs[NetStageCount] = {};
    // 여러 스레드가 나눠 도는 단계에서 스레드마다 일한 시간을 더한 것이다. 나눠 돌지 않는 단계는
    // 0이다.
    uint64 workNs[NetStageCount] = {};
    // 나눠 도는 동안 게임 스레드가 보낸 시간이다(NetJobTimes::elapsedNs). elapsedNs에 들어 있다.
    uint64 jobElapsedNs[NetStageCount] = {};
    // 가장 많을 때 함께 일한 스레드의 수다. 나눠 돈 것이 없으면 0이다.
    uint32 workers = 0;
    // 나눠 도는 일을 부동소수점 환경을 고쳐 돈 횟수다(NetJobTimes::repaired).
    uint32 repaired = 0;
    // 패킷을 만드는 데 가장 오래 걸린 연결 하나다. 진단 단계가 NetStatDetailed보다 낮으면 0이다.
    uint64 longestConnectionNs = 0;
    // 네트워크 할당기에 청한 수다. 위와 같을 때만 있다.
    uint64 allocations = 0;

    uint64 ElapsedNs(NetStage stage) const noexcept {
        return elapsedNs[static_cast<usize>(stage)];
    }

    uint64 WorkNs(NetStage stage) const noexcept {
        return workNs[static_cast<usize>(stage)];
    }

    // 모든 스레드가 이 단계에 쓴 시간이다. 나눠 도는 단계에도 게임 스레드가 혼자 하는 일이 섞여
    // 있으므로, 나눠 돈 구간만 스레드마다 일한 시간으로 바꾼다. 스레드가 밀려난 시간도 든다.
    uint64 CpuNs(NetStage stage) const noexcept {
        const usize index = static_cast<usize>(stage);
        const uint64 alone =
            elapsedNs[index] > jobElapsedNs[index] ? elapsedNs[index] - jobElapsedNs[index] : 0;
        return alone + workNs[index];
    }

    uint64 TotalNs() const noexcept {
        uint64 total = 0;
        for (const uint64 elapsed : elapsedNs) {
            total += elapsed;
        }

        return total;
    }
};

// 언제나 한 단계 안에 있고, 단계를 옮길 때 시각을 한 번만 읽는다. 그래서 단계의 합은 전체와 정확히
// 같다. 한 스레드가 쓴다. 도는 구간은 NetStageSpan이 연다.
class NetStageClock {
public:
    bool IsRunning() const noexcept {
        return isRunning_;
    }

    // stage로 옮기고 앞의 단계를 돌려준다. 잠깐 다른 단계의 일을 하면 이것으로 되돌아간다. 도는
    // 구간이 없으면 아무것도 하지 않는다.
    NetStage Enter(NetStage stage) noexcept {
        return isRunning_ ? Enter(stage, platform::MonotonicNanoseconds()) : stage_;
    }

    NetStage Enter(NetStage stage, uint64 nowNs) noexcept {
        const NetStage previous = stage_;
        if (isRunning_) {
            Add(nowNs);
            stage_ = stage;
            if (stage != previous) {
                Trace();
            }
        }

        return previous;
    }

    void Begin(NetStage stage, uint64 nowNs) noexcept {
        isRunning_ = true;
        stage_ = stage;
        sinceNs_ = nowNs;
        Trace();
    }

    void End(uint64 nowNs) noexcept {
        if (isRunning_) {
            Add(nowNs);
            isRunning_ = false;
        }
    }

    // 연결 하나의 패킷을 만드는 데 걸린 시간이다. 그사이 소켓에 쓴 시간은 뺀다. 가장 긴 것만
    // 남긴다.
    void NoteConnection(uint64 elapsedNs) noexcept {
        current_.longestConnectionNs =
            elapsedNs > current_.longestConnectionNs ? elapsedNs : current_.longestConnectionNs;
    }

    // stage에서 나눠 돈 것 하나다.
    void NoteWork(NetStage stage, const NetJobTimes& times) noexcept {
        if (isRunning_) {
            current_.workNs[static_cast<usize>(stage)] += times.workNs;
            current_.jobElapsedNs[static_cast<usize>(stage)] += times.elapsedNs;
            current_.workers = times.workers > current_.workers ? times.workers : current_.workers;
            current_.repaired += times.repaired;
        }
    }

    void NoteAllocations(uint64 count) noexcept {
        current_.allocations += count;
    }

    // 이번 tick에 모으는 중인 것이다.
    const NetStageTimes& Current() const noexcept {
        return current_;
    }

    // 마지막으로 끝낸 tick의 것이다.
    const NetStageTimes& Last() const noexcept {
        return last_;
    }

    // tick을 끝낸다. 모은 것이 Last가 되고 새로 모은다. 도는 구간은 그대로 이어진다.
    void FinishTick() noexcept {
        last_ = current_;
        current_ = {};
    }

    // 다른 단계에 들 때마다 그 단계를 trace에 더한다. 시험이 차례를 본다. nullptr이면 끈다.
    void SetTrace(Array<NetStage>* trace) noexcept {
        trace_ = trace;
    }

private:
    void Trace() noexcept {
        if (trace_ != nullptr) {
            (void)trace_->TryPushBack(stage_);
        }
    }

    void Add(uint64 nowNs) noexcept {
        current_.elapsedNs[static_cast<usize>(stage_)] += nowNs > sinceNs_ ? nowNs - sinceNs_ : 0;
        sinceNs_ = nowNs;
    }

    NetStageTimes current_{};
    NetStageTimes last_{};
    Array<NetStage>* trace_ = nullptr;
    uint64 sinceNs_ = 0;
    NetStage stage_ = NetStage::ReceiveSocket;
    bool isRunning_ = false;
};

// 범위 하나를 잰다. 이미 도는 구간 안이면 그 구간의 한 부분이 되고, 끝날 때 앞의 단계로 돌아간다.
// 받는 도중에 World를 닫으면 그 안에서 보내므로 겹칠 수 있다.
//
//   NetStageSpan span(clock, NetStage::SendPrepare);
//   Prepare();
//   (void)clock.Enter(NetStage::SendCapture);
//   Capture();
class NetStageSpan {
public:
    NetStageSpan(NetStageClock& clock, NetStage stage) noexcept
        : clock_(&clock), isOuter_(!clock.IsRunning()) {
        if (isOuter_) {
            clock.Begin(stage, platform::MonotonicNanoseconds());
        } else {
            previous_ = clock.Enter(stage);
        }
    }

    ~NetStageSpan() noexcept {
        if (isOuter_) {
            clock_->End(platform::MonotonicNanoseconds());
        } else {
            (void)clock_->Enter(previous_);
        }
    }

    NetStageSpan(const NetStageSpan&) = delete;
    NetStageSpan& operator=(const NetStageSpan&) = delete;

    // 바깥 구간이 없었다. 끝나면 모은 것을 게시해도 된다.
    bool IsOuter() const noexcept {
        return isOuter_;
    }

private:
    NetStageClock* clock_;
    NetStage previous_ = NetStage::ReceiveSocket;
    bool isOuter_;
};

} // namespace rocks::net
