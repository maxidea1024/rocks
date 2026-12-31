#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/Name.h>
#include <Object/ObjectHandle.h>

// 게임이 정하는 필터와 우선순위다(Docs/Design/GameNetworking 7.20·7.25–7.27절).
//
// 아래의 함수는 송신 패스와 진단에서만 불린다. 그 밖의 게임 스레드 코드에서는 필터가 보는 자기 표를
// 고쳐도 된다. 부르는 동안에는
// - 상태를 바꾸지 않는다. 여러 스레드가 함께 부를 수 있다.
// - 게임 객체를 열지 않고, 물리 질의처럼 게임 스레드에서만 되는 일을 하지 않는다. 시야는 World의
//   Tick에서 나눠 구해 표에 적고 여기서는 표만 읽는다.
// - NetHost와 복제를 쓰지 않는다. 바꾸거나 다른 연결의 상태를 읽으면 Fatal이고, 진단은
//   판정하는 중이라고만 답한다. 판정에 필요한 것은 인자와 자기 표에서 읽는다.
namespace rocks::net {

// 객체 하나가 쓰는 필터다.
struct NetCustomFilter {
    Name name{};
    // 필터가 볼 값이다(팀 번호 등).
    uint32 data = 0;
};

struct NetFilterConnection {
    uint32 connectionId = 0; // NetPlayer::ConnectionId
    // NetHost::SetFilterData로 정한 값이다. 정하지 않았으면 0이다.
    uint32 filterData = 0;
    // 보고 있는 자리들이다. 비어 있을 수 있다.
    Span<const Vec3d> views{};
};

struct NetFilterObject {
    // 자기 표에서 찾는 데만 쓴다.
    ObjectHandle actor{};
    uint32 filterData = 0; // ActorReplication::filterData
    // 루트가 없으면 거짓이다.
    bool hasPlace = false;
    Vec3d place{};
};

// 어느 연결이 객체를 받을지 게임이 정한다(UE UNetObjectFilter, AActor::IsNetRelevantFor). 소유한
// 연결은 답과 무관하게 받는다. 거리로 거르지 않으므로 필요하면 views로 거른다. 팀과 거리로만 거르면
// 복제 그룹과 Spatial이 낫다. 먼 것을 드물게 보내는 일은 그쪽에만 있다.
//
// 숨기는 Pawn이 든 무기는 Pawn과 같은 필터와 값을 정한다. 그러면 Pawn의 답을 함께 쓴다. 무기를
// Spatial로 두면 따로 거리로만 걸러지고, 그 자리가 숨은 Pawn의 자리를 알린다.
//
// 사용 예:
//   class TeamFilter final : public NetFilter {
//   public:
//       bool Allows(const NetFilterConnection& connection,
//                   const NetFilterObject& object) const noexcept override {
//           // 0은 정하지 않은 것이다. 견주기만 하면 정하지 않은 것끼리 서로 보인다.
//           return object.filterData != 0 && connection.filterData == object.filterData;
//       }
//   };
//
//   host.AddFilter(teamName, teamFilter);
//   host.SetFilterData(player.ConnectionId(), 2);
//   ghost.SetReplicationFilter(NetFilterKind::Custom, teamName);
//   ghost.SetReplicationFilterData(2);
class NetFilter {
public:
    virtual bool Allows(const NetFilterConnection& connection,
                        const NetFilterObject& object) const noexcept = 0;

    // 한 객체를 몇 송신 패스에 한 번 물을지다. 1–NetMaxSlicePasses다. Allows의 계산이 비쌀 때 쓴다.
    // 답이 바뀐 것이 그만큼 늦게 반영된다. 새 객체와 새 연결, 어느 쪽이든 filterData를 정한 것은
    // 이것과 무관하게 바로 묻는다. 더할 때 한 번 읽는다.
    virtual uint32 SlicePasses() const noexcept {
        return 1;
    }

    // 참이면 "아니오"가 net.interest.leave_delay_ms 동안 이어진 뒤에 빼낸다. 경계에서 들락거리는
    // 답을 막는다. 시야로 거르면 켜지 않는다. 그동안 벽 너머가 보인다. 더할 때 한 번 읽는다.
    virtual bool UsesLeaveDelay() const noexcept {
        return false;
    }

protected:
    ~NetFilter() = default;
};

inline constexpr uint32 NetMaxSlicePasses = 64;

struct NetPriorityObject {
    // Spatial이면 place는 함께 다니는 묶음의 뿌리의 것이다. Always와 OwnerOnly는 hasPlace가
    // 거짓이다.
    NetFilterObject object{};
    // 엔진의 식이 낸 답이다(0.01–100). 여기에 곱해 답하면 배율이 된다.
    double engineWeight = 1.0;
    float priority = 1.0f; // ActorReplication::priority
    // 반경에 대한 비다(0–1). 거리로 거르지 않는 것은 0이다.
    float distance = 0.0f;
    bool isOwned = false;
    bool isNew = false; // 아직 만들지 않았다
    bool hasReliableRpc = false;
};

// 회선이 모자랄 때 어느 객체가 얼마나 차지할지 게임이 정한다(UE UNetObjectPrioritizer). 서버에
// 하나다. 플레이어의 Controller·State·Pawn·보고 있는 대상과 파괴는 이것과 무관하게 먼저 간다.
class NetPrioritizer {
public:
    // 0.01–100으로 자른다. 기다린 시간은 엔진이 곱하므로 낮은 것도 끝내 간다. 유한하지 않으면
    // engineWeight를 쓰고 오류를 한 번 남긴다.
    virtual double Weigh(const NetFilterConnection& connection,
                         const NetPriorityObject& object) const noexcept = 0;

protected:
    ~NetPrioritizer() = default;
};

} // namespace rocks::net
