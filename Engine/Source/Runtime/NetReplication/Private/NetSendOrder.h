#pragma once

#include <Core/Assert.h>
#include <Core/Containers/Array.h>

namespace rocks::net {

// 연결 하나에 객체를 보내는 차례와 순서다(Docs/Design/GameNetworking 7.18·7.19절). 연결과 레코드를
// 모르고 수만 다룬다. 간격과 점수는 NetSendTable이 셈한다.

// 마지막으로 실은 순번 sent의 뒤로 자기 위상을 지났는지다. 한 번 지났으면 실을 때까지 참이다.
// phase는 묶음의 뿌리의 번호다. 순번이 32 bit의 끝에 가까워도 맞다.
constexpr bool NetIsSendTurn(uint32 revision, uint32 sent, uint32 phase, uint32 interval) noexcept {
    return (uint64{revision} + phase) / interval != (uint64{sent} + phase) / interval;
}

// 보낼 객체를 점수가 큰 것부터 준다. 같은 점수면 번호를 순번만큼 돌린 차례다. 할당은 TryReserve만
// 한다.
//
// 사용 예:
//   ROCKS_TRY(queue.TryReserve(knownCount));
//   queue.Start(slotCount, revision);
//   queue.Add(object, score); // 객체마다
//   queue.Build();
//   while (!queue.IsEmpty()) { Write(queue.Pop()); }
class ROCKS_NETREPLICATION_API NetSendQueue {
public:
    NetSendQueue() noexcept;

    // 객체 count개까지 한꺼번에 담을 수 있게 한다. 줄이지 않는다. 오류: OutOfMemory.
    Result<void> TryReserve(usize count) noexcept;

    // 비운다. slotCount는 객체 번호의 수이고(담는 수가 아니다) 0이 아니다. 같은 점수의 차례가
    // 이것으로 돌아간다. revision마다 시작하는 번호가 하나씩 밀린다.
    void Start(uint32 slotCount, uint32 revision) noexcept {
        entries_.Clear();
        setAside_.Clear();
        count_ = slotCount;
        first_ = slotCount - revision % slotCount;
    }

    // Build 앞에 하나씩 넣는다. 한 객체는 한 번만 넣는다. TryReserve한 수를 넘으면 Fatal이다.
    void Add(uint32 index, double score) noexcept {
        ROCKS_ASSERT(index < count_);
        if (entries_.Size() == entries_.Capacity()) {
            FailFull();
        }

        // 둘 다 count_를 넘지 않으므로 나누지 않아도 된다.
        const uint32 turn = index + first_;
        (void)entries_.TryPushBack(
            Entry{.score = score, .turn = turn < count_ ? turn : turn - count_, .index = index});
    }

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

    [[noreturn]] static void FailFull() noexcept;

    Array<Entry> entries_;
    Array<Entry> setAside_;
    Entry last_{};
    uint32 count_ = 0; // Start가 받은 것
    uint32 first_ = 0; // 번호 0의 차례다. 1부터 count_까지다
};

} // namespace rocks::net
