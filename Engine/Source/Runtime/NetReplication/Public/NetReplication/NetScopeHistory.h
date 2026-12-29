#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <NetReplication/NetObjectId.h>

namespace rocks::net {

// 연결의 범위에 들거나 난 까닭이다(Docs/Design/GameNetworking 7.31절).
enum class NetScopeCause : uint8 {
    Judged,   // 거리, 소유, 고정, 의존을 판정했다
    Cells,    // 자리의 셀을 갖고 있지 않다
    Filter,   // 사용자 필터가 답했다
    NoFilter, // 사용자 필터의 등록이 없어졌다
    Gates,    // 소유자, 그룹, 필터의 종류가 바뀌었다
};

struct NetScopeChange {
    uint32 pass = 0; // NetServerReplication::Revision
    NetObjectId object{};
    bool entered = false;
    NetScopeCause cause = NetScopeCause::Judged;
};

// 연결 하나의 범위와 송신의 수다. entered, left, deferred, skipped는 연결을 더한 때부터 쌓인다.
struct NetLinkCounts {
    // 아래 둘은 연결을 돌아가며 세므로 연결의 수만큼 묵은 값일 수 있다.
    uint32 scope = 0;   // 받는 중인 객체
    uint32 leaving = 0; // 그 가운데 떠남 지연이 지나면 뺄 것
    // 접속, 등록, 끝남, 레벨의 번호 때문에 들고 난 것은 넣지 않는다.
    uint64 entered = 0;
    uint64 left = 0;
    // 마지막으로 보낼 순서를 정한 뒤의 패스다. 보낸 뒤에 읽어 0이 아니면 회선이 막혀 아래의 셋이
    // 그만큼 묵었다. JudgePass와 보내기 사이에는 이번 패스가 들어 1부터다.
    uint32 unsentPasses = 0;
    uint32 pending = 0;     // 차례가 온, 필수가 아닌 객체
    uint32 starved = 0;     // 그 가운데 NetSendSettings::starvePasses보다 오래 기다린 것
    uint32 longestWait = 0; // 그 가운데 가장 오래 기다린 패스
    uint64 deferred = 0;    // 앞에서 들어가지 않던 것부터 실은 패킷
    uint64 skipped = 0;     // 보낼 것이 있지만 간격 때문에 넘긴 (객체, 패스)
};

// 최근에 들고 난 것이다. "언제 왜 나갔나"는 지금의 상태로 답할 수 없다.
class NetScopeHistory {
public:
    static constexpr uint32 Capacity = 256;

    ROCKS_NETREPLICATION_API NetScopeHistory() noexcept;
    NetScopeHistory(const NetScopeHistory&) = delete;
    NetScopeHistory& operator=(const NetScopeHistory&) = delete;

    // Add 앞에 부른다. 오류: OutOfMemory.
    ROCKS_NETREPLICATION_API Result<void> TryInitialize() noexcept;
    // 가득 차면 가장 묵은 것을 덮는다.
    ROCKS_NETREPLICATION_API void Add(const NetScopeChange& change) noexcept;

    uint32 Count() const noexcept {
        return total_ < Capacity ? static_cast<uint32>(total_) : Capacity;
    }

    // 0이 가장 새것이다. age는 Count보다 작다.
    ROCKS_NETREPLICATION_API const NetScopeChange& At(uint32 age) const noexcept;

private:
    Array<NetScopeChange> changes_;
    uint64 total_ = 0;
};

} // namespace rocks::net
