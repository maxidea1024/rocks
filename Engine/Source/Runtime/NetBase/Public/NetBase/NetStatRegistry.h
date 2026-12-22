#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <NetBase/NetStat.h>

namespace rocks {
class TraceCounter;
}

namespace rocks::net {

// 등록할 수 있는 통계의 최대 수다. 통계는 코드에 적힌 서술이므로 늘어나는 양이 정해져 있다.
inline constexpr uint32 NetStatRegistryCapacity = 512;

// 이 프로세스에서 host가 맡은 역할이다. Trace 이름을 가른다(net.sv.… · net.cl.…).
enum class NetStatRole : uint8 {
    Server,
    Client
};

inline constexpr usize NetStatRoleCount = 2;

struct NetStatLayout {
    // 등록한 통계 수다(모든 범위).
    uint32 statCount = 0;
    // 그 통계들이 이 범위에서 쓰는 칸 수다.
    uint32 cellCount = 0;
};

// 프로세스에 하나인 통계 서술의 표다(Docs/Design/GameNetworking 10.2절). 값은 갖지 않는다. 통계마다
// 번호와, 범위별 블록 안의 칸을 정한다.
//
// 모듈이 시작할 때 자기 통계를 한 번 등록한다. 블록과 publisher의 크기는 만들 때의 등록 내용으로
// 정해지므로, 그 뒤에 등록한 통계는 먼저 만든 블록·publisher에서 세지 않는다. 할당하지 않고, 어느
// 스레드에서 불러도 된다. 등록은 지우지 않는다. 통계 객체는 프로세스가 네트워크를 쓰는 동안 살아
// 있어야 한다.
class ROCKS_NETBASE_API NetStatRegistry {
public:
    // stats를 모두 등록하거나 하나도 등록하지 않는다. 이미 등록한 같은 객체는 건너뛴다(여러 번
    // 불러도 된다). 다른 객체가 같은 이름을 쓰면 AlreadyExists, 표가 차면 CapacityExceeded다.
    static Result<void> TryRegister(Span<NetStat* const> stats) noexcept;

    static uint32 Count() noexcept;

    // index번째 통계다. index는 Count()보다 작아야 한다.
    static const NetStat& At(uint32 index) noexcept;

    // 정확히 일치하는 이름을 찾는다. 없으면 null이다.
    static const NetStat* Find(StringView name) noexcept;

    // 이 범위의 블록 하나를 만드는 데 필요한 수다. 등록과 겹쳐도 두 값이 같은 시점의 것이다.
    static NetStatLayout Layout(NetStatScope scope) noexcept;

    // publisher가 값을 내는 Trace 카운터다. 두 번째는 p95이며 counter와 host gauge에서는 쓰지
    // 않는다.
    static TraceCounter& ValueTrace(uint32 index, NetStatRole role) noexcept;
    static TraceCounter& HighTrace(uint32 index, NetStatRole role) noexcept;
};

} // namespace rocks::net
