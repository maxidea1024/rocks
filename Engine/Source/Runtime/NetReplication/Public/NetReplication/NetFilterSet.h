#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <NetReplication/NetFilter.h>

namespace rocks::net {

// 이름으로 찾는 필터의 목록이다(Docs/Design/GameNetworking 7.25절). NetServerReplication이 갖고
// 있고, 밖에서는 그 함수를 쓴다. 등록하지 않은 이름도 쓰는 객체가 있으면 항목이 있고, 만든 항목은
// 지우지 않는다. 번호 0은 이름을 정하지 못한 객체의 것이다.
class NetFilterSet {
public:
    struct Entry {
        Name name{};
        const NetFilter* filter = nullptr;
        uint32 slicePasses = 1;
        bool usesLeaveDelay = false;
        // 등록되지 않았다고 알렸다.
        bool isTold = false;
        // 아래는 진단이 본다(FinishPass).
        uint64 asked = 0; // 이 필터를 더한 뒤로 물은 수다
        uint32 askedPass = 0;
        uint32 askedInPass = 0; // askedPass에 물은 수다
        // 시간을 잰 마지막 패스에, 잰 연결들에 물은 수와 걸린 시간이다. 재지 않았으면 0이다.
        uint32 timedAsked = 0;
        uint64 timedNs = 0;
    };

    // 한 패스에 worker 하나가 물은 것이다.
    struct Tally {
        uint32 asked = 0;
        uint32 timedAsked = 0;
        uint64 timedNs = 0;
    };

    // 이만큼의 (패스, 연결)마다 하나의 시간을 잰다. 2의 거듭제곱이면 조각과 맞물려 늘 같은 객체를
    // 잰다.
    static constexpr uint32 TimedPeriod = 61;

    ROCKS_NETREPLICATION_API NetFilterSet() noexcept;
    NetFilterSet(const NetFilterSet&) = delete;
    NetFilterSet& operator=(const NetFilterSet&) = delete;

    // 이름의 번호다. 없으면 필터가 없는 항목을 만든다. 오류: OutOfMemory.
    ROCKS_NETREPLICATION_API Result<uint32> TryIntern(Name name) noexcept;

    // 이름의 번호를 준다. filter는 Remove까지 산다. 오류: 빈 이름이거나 SlicePasses가 범위 밖이면
    // InvalidArgument, 이미 있으면 AlreadyExists, OutOfMemory.
    ROCKS_NETREPLICATION_API Result<uint32> TryAdd(Name name, const NetFilter& filter) noexcept;

    // 뺀 이름의 번호다. 등록되지 않은 이름이면 0이다.
    ROCKS_NETREPLICATION_API uint32 Remove(Name name) noexcept;

    // 없는 번호면 필터가 없는 항목이다.
    const Entry& At(uint32 number) const noexcept {
        return number < entries_.Size() ? entries_[number] : none_;
    }

    // number는 TryIntern이나 TryAdd가 준 것이다.
    void SetTold(uint32 number) noexcept {
        entries_[number].isTold = true;
    }

    // pass는 1부터다. 이 패스에 이 연결에 묻는 시간을 재는가. 첫 패스의 첫 연결은 잰다.
    static bool IsTimed(uint32 pass, uint32 connection) noexcept {
        return (uint64{pass} + connection - 2) % TimedPeriod == 0;
    }

    // 묻는 worker가 이만큼이다. 하나는 이름이 있으면 언제나 있다. 실패해도 앞의 것은 그대로다.
    // 오류: OutOfMemory.
    ROCKS_NETREPLICATION_API Result<void> TryReserveWorkers(uint32 workers) noexcept;

    // worker가 이번 패스에 적는 자리다. 다른 worker의 것과 함께 써도 된다.
    Tally& TallyOf(uint32 worker, uint32 number) const noexcept {
        return tallies_[worker]->items[number];
    }

    // worker들이 pass에 적은 것을 더하고 비운다.
    ROCKS_NETREPLICATION_API void FinishPass(uint32 pass) noexcept;

    // 번호는 1부터 이것 앞까지다.
    uint32 End() const noexcept {
        return static_cast<uint32>(entries_.Size());
    }

private:
    // 이웃한 worker와 캐시 줄을 나누지 않는다.
    struct alignas(64) Tallies {
        Tallies() noexcept;

        Array<Tally> items; // entries_와 같은 수다
    };

    uint32 Find(Name name) const noexcept;

    Entry none_{};
    Array<Entry> entries_; // 처음 이름을 더할 때 0번을 함께 만든다
    Array<UniquePtr<Tallies>> tallies_;
};

} // namespace rocks::net
