#pragma once

#include <Core/Containers/Array.h>
#include <Gameplay/NetStepSubsystem.h>
#include <NetPrediction/NetControlLayout.h>
#include <NetPrediction/NetInputQueue.h>
#include <NetReplication/NetSchemaTable.h>
#include <NetReplication/NetServerReplication.h>

namespace rocks::net {

// 서버에서 접속자 하나가 조종하는 묶음이다(Docs/Design/GameNetworking 9.21절). 조종하는 Actor들과
// 그 Component 가운데 스텝에 등록한 것을 구성원으로 삼고, 그 접속자가 보낸 입력으로 스텝을 돌린다.
//
// 구성원이 바뀌어도 남은 것의 차례는 그대로이고 새 것은 끝에 든다. 입력 자리를 얻지 못한 것도
// 구성원이다. 클라이언트에는 알리지 않고 중립 입력으로 돈다.
//
// 사용 예:
//   control.Sync(steps, actors, schemas, ticks.Inputs());        // 스텝마다, 입력을 정하기 앞에
//   ticks.Run(tick, receiveNs, {.references = &references});
//   control.Run(steps, ticks.Inputs().Group(), step, references);
//   ticks.SetLayout(control.Describe(references, members));      // 송신마다
class NetServerControl {
public:
    // 구성원을 actors의 지금 등록에 맞춘다. 앞의 Actor가 먼저 든다. 메모리가 모자라 넣지 못한 것은
    // 다음에 다시 한다.
    ROCKS_NETGAME_API void Sync(const NetStepSubsystem& steps, Span<const ObjectHandle> actors,
                                const NetSchemaTable& schemas, NetInputQueue& inputs) noexcept;

    // 구성원의 스텝을 돌린다. 게임 코드가 돈다. step의 flags, randomSeed, 입력은 여기서 채운다.
    ROCKS_NETGAME_API void Run(NetStepSubsystem& steps, const NetInputGroup& inputs,
                               NetStepContext step, NetReferenceCodec& references) noexcept;

    // 이 접속자가 actor의 루트를 스스로 옮기는지다(NetSteppable::MovesRoot). 옮기는 구성원을 그쪽에
    // 알릴 수 있을 때만 참이다(Describe).
    ROCKS_NETGAME_API bool MovesRootOf(const NetStepSubsystem& steps, ObjectHandle actor,
                                       NetReferenceCodec& references) const noexcept;

    // 구성원의 CaptureState를 부른 뒤다. Predicted 필드를 클라이언트가 받을 값으로 맞추고 바뀐
    // 것으로 표시한다. 두 쪽이 다음 스텝을 같은 값에서 시작한다.
    void EndStep(NetStepSubsystem& steps, const NetServerReplication& replication,
                 const NetSchemaTable& schemas, ObjectRegistry& registry,
                 const ObjectAccessContext& access) noexcept;

    // 클라이언트에 알릴 구성을 members에 채워 그 부분을 돌려준다. 번호가 없는 것은 뺀다. 복제하지
    // 않는 Component는 번호가 생기지 않으므로 오류를 한 번 남긴다.
    ROCKS_NETGAME_API Span<const NetControlMember>
    Describe(NetReferenceCodec& references,
             NetControlMember (&members)[NetMaxInputMembers]) noexcept;

private:
    struct Member {
        ObjectHandle object;
        ObjectHandle actor;
        TypeId inputType{};
        uint16 input = 0; // 알리는 번호다
        uint8 slot = 0;
        bool hasSlot = false;
        bool isTold = false;    // 입력 없이 도는 까닭을 남겼다
        bool isKept = false;    // Sync가 쓴다
        bool isSettled = false; // EndStep이 쓴다
        bool isReal = false;    // 이 스텝의 입력이 그 tick의 것이다
    };

    Member* Find(ObjectHandle object) noexcept;
    static void TryGiveSlot(Member& member, const NetSchemaTable& schemas,
                            NetInputQueue& inputs) noexcept;

    Array<Member> members_{NetAllocator()};
};

} // namespace rocks::net
