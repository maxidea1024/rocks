#pragma once

#include <Core/Containers/Array.h>
#include <NetReplication/NetSendSettings.h>

namespace rocks::net {

// 연결 하나에 객체를 보내는 간격과 순서다(Docs/Design/GameNetworking 7.18·7.19절). 연결과 레코드를
// 모르고 수만 다룬다.

// 객체가 몇 패스마다 차례인지다. 1 이상이다. distance는 NetInterest::DistanceOf의 값이고,
// usesDistance가 거짓이면 보지 않는다.
ROCKS_NETREPLICATION_API uint32 NetSendInterval(const NetSendSettings& settings, uint32 minInterval,
                                                uint8 distance, bool usesDistance) noexcept;

// 마지막으로 실은 순번 sent의 뒤로 자기 위상을 지났는지다. 한 번 지났으면 실을 때까지 참이다.
// phase는 묶음의 뿌리의 번호다. 순번이 32 bit의 끝에 가까워도 맞다.
constexpr bool NetIsSendTurn(uint32 revision, uint32 sent, uint32 phase, uint32 interval) noexcept {
    return (uint64{revision} + phase) / interval != (uint64{sent} + phase) / interval;
}

struct NetSendScore {
    float priority = 1.0f;
    uint8 distance = 0; // NetInterest::DistanceOf
    bool isOwned = false;
    bool isNew = false;       // 아직 만들지 않았다
    bool hasReliable = false; // 신뢰 RPC가 걸렸다
    uint32 waited = 0;        // 보낼 것이 된 뒤의 패스 수
    uint32 interval = 1;
};

// 간격을 뺀 기다린 패스다. 1 이상이다.
constexpr uint32 NetWaitedPasses(uint32 waited, uint32 interval) noexcept {
    return waited > interval ? waited - (interval - 1) : 1;
}

// 회선이 모자랄 때 차지하는 몫이다. 기다린 것은 넣지 않는다. 0.01–100이다.
ROCKS_NETREPLICATION_API double WeightOf(const NetSendSettings& settings,
                                         const NetSendScore& of) noexcept;
// weight를 같은 범위로 자르고 기다린 것을 곱한다. weight는 유한하다.
ROCKS_NETREPLICATION_API double ScoreOf(const NetSendSettings& settings, const NetSendScore& of,
                                        double weight) noexcept;

// 큰 것이 먼저다. 언제나 유한하고 0보다 크다.
inline double ScoreOf(const NetSendSettings& settings, const NetSendScore& of) noexcept {
    return ScoreOf(settings, of, WeightOf(settings, of));
}

// 보낼 객체를 점수가 큰 것부터 준다. 같은 점수면 번호를 순번만큼 돌린 차례다. 할당은 TryReserve만
// 한다.
//
// 사용 예:
//   ROCKS_TRY(queue.TryReserve(knownCount));
//   queue.Start(slotCount);
//   queue.Add(object, score, revision); // 객체마다
//   queue.Build();
//   while (!queue.IsEmpty()) { Write(queue.Pop()); }
class ROCKS_NETREPLICATION_API NetSendQueue {
public:
    NetSendQueue() noexcept;

    // 객체 count개까지 한꺼번에 담을 수 있게 한다. 줄이지 않는다. 오류: OutOfMemory.
    Result<void> TryReserve(usize count) noexcept;

    // 비운다. slotCount는 객체 번호의 수이고(담는 수가 아니다), 같은 점수의 차례가 이것으로
    // 돌아간다.
    void Start(uint32 slotCount) noexcept {
        entries_.Clear();
        setAside_.Clear();
        count_ = slotCount;
    }

    // Build 앞에 하나씩 넣는다. 한 객체는 한 번만 넣는다. TryReserve한 수를 넘으면 Fatal이다.
    void Add(uint32 index, double score, uint32 revision) noexcept;
    void Build() noexcept;

    bool IsEmpty() const noexcept {
        return entries_.IsEmpty();
    }

    // 비어 있지 않아야 한다.
    uint32 Pop() noexcept;
    // 마지막 Pop이 준 것이 들어가지 않았다. ReturnSetAside까지 다시 주지 않는다.
    void SetAside() noexcept;

    usize SetAsideCount() const noexcept {
        return setAside_.Size();
    }

    // 미뤄 둔 것을 돌려놓는다. 다음 패킷에서 자기 점수의 자리에 온다.
    void ReturnSetAside() noexcept;

private:
    struct Entry {
        double score = 0.0;
        uint32 turn = 0;
        uint32 index = 0;
    };

    struct Later {
        bool operator()(const Entry& left, const Entry& right) const noexcept {
            return left.score != right.score ? left.score < right.score : left.turn > right.turn;
        }
    };

    Array<Entry> entries_;
    Array<Entry> setAside_;
    Entry last_{};
    uint32 count_ = 0; // Start가 받은 것
};

} // namespace rocks::net
