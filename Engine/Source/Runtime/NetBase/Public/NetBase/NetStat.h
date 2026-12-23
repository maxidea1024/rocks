#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Text/StringView.h>
#include <Platform/Atomics.h>

namespace rocks::net {

enum class NetStatKind : uint8 {
    Counter,   // 누적 횟수·byte. NetStatBlock::Add
    Gauge,     // 지금 값. NetStatBlock::Set
    Histogram, // 값의 분포. NetStatBlock::Record
};

// 값 묶음(NetStatBlock) 하나가 대표하는 것이다. Queue·Fleet는 매치메이킹이 쓴다.
enum class NetStatScope : uint8 {
    Host,
    Lane,
    Connection,
    Path,
    Schema,
    Rpc,
    Filter,
    Queue,
    Fleet,
};

inline constexpr usize NetStatScopeCount = 9;

// 표시 단위다. 히스토그램에서는 가장 작은 bucket의 경계도 정한다(NetHistogramFirstBound).
enum class NetStatUnit : uint8 {
    Count,
    Bytes,
    Bits,
    Nanoseconds,
    Milliseconds,
    Seconds,
    Percent,
    Centimeters,
    Ticks,
    Hertz,
};

// 진단 단계다(Docs/Design/GameNetworking 10.1절).
inline constexpr uint8 NetStatAlways = 0;
inline constexpr uint8 NetStatDetailed = 1;
inline constexpr uint8 NetStatOnRequest = 2;

inline constexpr usize NetStatMaxNameBytes = 64;
inline constexpr uint32 NetStatUnregistered = NumericLimits<uint32>::Max();

namespace detail {

// constexpr이 아닌 함수를 부르면 consteval 생성이 컴파일 오류가 되고, 오류 문구에 함수 이름이
// 나온다.
void NetStatError_InvalidName() noexcept;
void NetStatError_InvalidTier() noexcept;
void NetStatError_MissingHelp() noexcept;

// "net." 뒤로 [a-z][a-z0-9_]* 마디가 점으로 이어진 이름인지 본다.
constexpr bool IsValidNetStatName(StringView name) noexcept {
    constexpr StringView Prefix("net.");
    if (name.ByteCount() <= Prefix.ByteCount() || name.ByteCount() > NetStatMaxNameBytes ||
        !(name.SliceBytes(0, Prefix.ByteCount()) == Prefix)) {
        return false;
    }

    bool atStart = true;
    for (const char c : name) {
        const bool letter = c >= 'a' && c <= 'z';
        const bool digit = c >= '0' && c <= '9';
        if (c == '.') {
            if (atStart) {
                return false;
            }

            atStart = true;
        } else if (letter || (!atStart && (digit || c == '_'))) {
            atStart = false;
        } else {
            return false;
        }
    }

    return !atStart;
}

} // namespace detail

// 통계 하나의 정적 서술이다(Docs/Design/GameNetworking 10.2절). 값은 갖지 않는다 — 값은 범위
// 인스턴스(연결 하나, lane 하나)의 NetStatBlock에 있다. 헤더에 선언하고 정의는 모듈의 .cpp 하나에
// 둔다.
//
// 사용 예:
//   // NetSocketStats.h
//   extern ROCKS_NETSOCKET_API constinit NetStat StatSocketRecvBytes;
//   // NetSocketStats.cpp
//   constinit NetStat StatSocketRecvBytes{"net.socket.recv_bytes", NetStatKind::Counter,
//                                         NetStatScope::Lane, NetStatAlways, NetStatUnit::Bytes,
//                                         "Bytes received from the socket"};
//   // 모듈이 시작할 때 한 번
//   NetStatRegistry::TryRegister(stats);
//   // 뜨거운 경로
//   block.Add(StatSocketRecvBytes, byteCount);
//
// 이름은 소문자 점 경로 "net.<영역>.<이름>"이고 틀리면 컴파일 오류다. help는 영어 한 줄이다. 이름과
// help는 정적 수명 문자열이어야 한다.
class NetStat {
public:
    consteval NetStat(const char* name, NetStatKind kind, NetStatScope scope, uint8 tier,
                      NetStatUnit unit, const char* help) noexcept
        : name_(name), help_(help), kind_(kind), scope_(scope), tier_(tier), unit_(unit) {
        if (!detail::IsValidNetStatName(StringView(name))) {
            detail::NetStatError_InvalidName();
        }

        if (tier > NetStatOnRequest) {
            detail::NetStatError_InvalidTier();
        }

        if (help == nullptr || help[0] == '\0') {
            detail::NetStatError_MissingHelp();
        }
    }

    NetStat(const NetStat&) = delete;
    NetStat& operator=(const NetStat&) = delete;

    const char* Name() const noexcept {
        return name_;
    }

    const char* Help() const noexcept {
        return help_;
    }

    NetStatKind Kind() const noexcept {
        return kind_;
    }

    NetStatScope Scope() const noexcept {
        return scope_;
    }

    uint8 Tier() const noexcept {
        return tier_;
    }

    NetStatUnit Unit() const noexcept {
        return unit_;
    }

    // 등록부 안의 번호다. 등록하기 전에는 NetStatUnregistered다.
    uint32 Index() const noexcept {
        return index_.Load<platform::MemoryOrder::Relaxed>();
    }

    // 이 범위의 블록 안에서 값이 시작하는 칸이다. 등록하기 전에는 NetStatUnregistered다.
    uint32 Cell() const noexcept {
        return cell_.Load<platform::MemoryOrder::Relaxed>();
    }

private:
    friend class NetStatRegistry;

    const char* name_;
    const char* help_;
    NetStatKind kind_;
    NetStatScope scope_;
    uint8 tier_;
    NetStatUnit unit_;
    platform::Atomic<uint32> index_{NetStatUnregistered};
    platform::Atomic<uint32> cell_{NetStatUnregistered};
};

} // namespace rocks::net
