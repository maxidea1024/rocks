#pragma once

#include <Gameplay/NetStepSubsystem.h>
#include <NetPrediction/NetControlLayout.h>
#include <NetPrediction/NetInputGroup.h>
#include <NetReplication/NetSchemaTable.h>

namespace rocks::net {

// 이쪽이 조종하는 묶음이다(Docs/Design/GameNetworking 9.21절). 서버가 알린 구성의 차례로 입력을
// 만들어 적고, 서버가 쓸 값으로 되돌려 스텝을 돌린다. 서버의 짝은 NetServerControl이다.
//
// 아직 이쪽에 없는 구성원은 빼고 나머지를 돌린다. 생기면 다음 스텝부터 든다.
//
// 사용 예:
//   control.Run(steps, ticks.Layout(), schemas, step, references, history.Begin(tick));
class NetClientControl {
public:
    struct Member {
        ObjectHandle object;
        NetControlMember told{};

        friend bool operator==(const Member&, const Member&) noexcept = default;
    };

    // 스텝 하나를 돌린다. 게임 코드가 돈다. inputs에는 서버에 보낼 이 스텝의 입력을 적는다. step의
    // flags, randomSeed, 입력은 여기서 채운다.
    ROCKS_NETGAME_API void Run(NetStepSubsystem& steps, const NetControlLayout& layout,
                               const NetSchemaTable& schemas, NetStepContext step,
                               NetReferenceCodec& references, NetInputPieces& inputs) noexcept;

    // 지금 구성원의 스텝을 새 입력 없이 돌린다. recorded는 그 tick에 적어 둔 입력이고, null이면
    // 앞의 입력을 되풀이해(NetInputGroup::Advance) repeated에 적는다. 입력은 여기서 채우고 flags는
    // step의 것을 쓴다.
    void Replay(NetStepSubsystem& steps, NetStepContext step, NetReferenceCodec& references,
                const NetInputPieces* recorded, NetInputPieces* repeated = nullptr) noexcept;

    // 구성원을 서버가 알린 구성에 맞춘다. Run도 부른다.
    void Sync(const NetStepSubsystem& steps, const NetControlLayout& layout,
              const NetSchemaTable& schemas, NetReferenceCodec& references) noexcept;

    // 지금 돌리는 구성원이다. 다음 Sync까지 유효하다.
    Span<const Member> Members() const noexcept {
        return Span<const Member>(members_, group_.Count());
    }

    usize Count() const noexcept {
        return group_.Count();
    }

private:
    // group_의 지금 입력을 구성원에 넣고 차례로 돌린다.
    void StepMembers(NetStepSubsystem& steps, NetStepContext step,
                     const NetValueContext& values) noexcept;

    // group_의 구성원과 차례가 같다.
    Member members_[NetMaxInputMembers];
    NetInputGroup group_;
};

} // namespace rocks::net
