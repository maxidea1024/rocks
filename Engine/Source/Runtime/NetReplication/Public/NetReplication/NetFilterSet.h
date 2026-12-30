#pragma once

#include <Core/Containers/Array.h>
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
        // 아래는 진단이 본다(NoteAsked).
        uint64 asked = 0; // 이 필터를 더한 뒤로 물은 수다
        uint32 askedPass = 0;
        uint32 askedInPass = 0; // askedPass에 물은 수다
        uint32 rounds = 0;      // 하나라도 물은 객체의 수다
        // 마지막으로 잰 객체 하나의 것이다. 재지 않았으면 0이다.
        uint32 timedAsked = 0;
        uint64 timedNs = 0;
    };

    // 이만큼 물은 객체마다 하나의 시간을 잰다. 2의 거듭제곱이면 조각과 맞물려 늘 같은 객체를 잰다.
    static constexpr uint32 TimedRounds = 61;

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

    // 다음에 물을 객체의 시간을 재는가.
    bool IsTimed(uint32 number) const noexcept {
        return entries_[number].rounds % TimedRounds == 0;
    }

    // 객체 하나를 pass에 연결 asked개에 대해 물었다. elapsedNs는 IsTimed였을 때 걸린 시간이다.
    ROCKS_NETREPLICATION_API void NoteAsked(uint32 number, uint32 pass, uint32 asked,
                                            uint64 elapsedNs) noexcept;

    // 번호는 1부터 이것 앞까지다.
    uint32 End() const noexcept {
        return static_cast<uint32>(entries_.Size());
    }

private:
    uint32 Find(Name name) const noexcept;

    Entry none_{};
    Array<Entry> entries_; // 처음 이름을 더할 때 0번을 함께 만든다
};

} // namespace rocks::net
