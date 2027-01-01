#pragma once

#include <Core/Result.h>
#include <NetBase/NetAddress.h>
#include <NetLoad/NetLoadRun.h>
#include <NetSession/NetServerBrowser.h>

namespace rocks {
class ModuleLoader;
class World;
struct EngineConfig;
struct TimeStepPolicy;
} // namespace rocks

// 부하 장면의 서버만 띄운다(Docs/Design/GameNetworking 7.59절). 접속자는 다른 프로세스의 봇이다.
namespace rocks::net {

class NetHost;

struct NetLoadServeDesc {
    // 서버가 들을 IP 주소와 포트다. 포트가 0이면 OS가 고른다.
    NetAddress address = NetAddress::Ipv4Loopback(NetDefaultGamePort);
    // 엔진을 시작하기 앞에 한 번 부른다. frame의 간격을 지키고 끝낼 때를 정하는 hook을 여기서
    // 넣는다(ServerLoop::Configure). 넣지 않으면 쉬지 않고 돌고 서버가 죽을 때만 끝난다.
    void (*configure)(void* context, EngineConfig& engine,
                      TimeStepPolicy& timeStep) noexcept = nullptr;
    // 장면을 다 채우고 첫 frame을 돌기 앞에 한 번 부른다. 받은 것은 ServeNetLoad가 돌아올 때까지
    // 유효하다.
    void (*onStarted)(void* context, NetHost& host, World& world) noexcept = nullptr;
    void* context = nullptr;
};

// 서버가 혼자 낼 수 있는 장면인지다. 나머지는 봇이 장면에 맞춰 움직여야 한다.
constexpr bool IsServableScene(NetLoadScene scene) noexcept {
    return scene == NetLoadScene::Steady || scene == NetLoadScene::Crowd ||
           scene == NetLoadScene::Mixed;
}

// 장면을 OS 소켓과 실제 시계로 돌린다. 엔진이 끝날 때까지 돌아오지 않는다. 접속자의 Pawn은 장면이
// 움직이고, 나간 접속자의 자리는 다음 접속자가 쓴다. desc.connections는 정원이다. warmTicks와
// ticks는 쓰지 않는다. 지표와 캡처는 설정의 기본값대로 돈다. 프로세스에 하나만, 한 스레드에서
// 부른다.
//
// 오류: 값이나 주소가 틀렸거나 IsServableScene이 아니면 InvalidArgument, 도는 중에 소켓이 죽었으면
// 그 오류, 엔진과 소켓의 것, OutOfMemory.
//
// 사용 예:
//   NetLoadServeDesc serve;
//   serve.context = &loop;
//   serve.configure = [](void* context, EngineConfig& engine, TimeStepPolicy& timeStep) noexcept {
//       static_cast<ServerLoop*>(context)->Configure(engine, timeStep);
//   };
//   auto served = ServeNetLoad(context.Modules(), {.connections = 500}, serve);
ROCKS_NETLOAD_API Result<void> ServeNetLoad(ModuleLoader& modules, const NetLoadDesc& desc,
                                            const NetLoadServeDesc& serve) noexcept;

} // namespace rocks::net
