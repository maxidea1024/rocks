#pragma once

#include <Base/Types.h>

// RPC 함수의 지정자 데이터다(Docs/Design/GameNetworking 8.1·8.10절). 메타 컴파일러가
// ROCKS_FUNCTION의 Rpc 지정자를 이 값으로 싣고, NetReplication이 읽어 RPC 표를 만든다. 데이터만
// 있으므로 RPC를 선언하는 모듈은 네트워크 모듈에 의존하지 않는다.
namespace rocks {

// RPC가 도는 곳이다(Rpc). 값은 schema 해시에 들어가므로 새 방향은 끝에 붙인다.
enum class RpcTarget : uint8 {
    Server,      // 서버. 소유한 클라이언트가 부른다
    OwnerClient, // 객체를 소유한 클라이언트. 서버가 부른다
    AllClients   // 객체를 받고 있는 모든 클라이언트. 서버가 부른다
};

// 사용 예:
//   // ROCKS_FUNCTION(Rpc = "Server", Reliable, NetRateLimit = 10)
//   constexpr FunctionNetMeta AimNet{
//       .target = RpcTarget::Server, .reliable = true, .rateLimit = 10.0};
struct FunctionNetMeta {
    RpcTarget target = RpcTarget::Server;
    bool reliable = false;
    // 소유 클라이언트에는 보내지 않는다(SkipOwner — AllClients만).
    bool skipOwner = false;
    // 초당 허용하는 횟수다(NetRateLimit — Server만). 0이면 엔진 기본값이다.
    double rateLimit = 0.0;
    // 한꺼번에 허용하는 횟수다(NetBurst). 0이면 rateLimit의 2배를 올림한 값이다.
    uint32 burst = 0;
};

} // namespace rocks
