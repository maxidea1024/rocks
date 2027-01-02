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
    // 스텝 하나를 돌린다. 게임 코드가 돈다. inputs에는 서버에 보낼 이 스텝의 입력을 적는다. step의
    // flags, randomSeed, 입력은 여기서 채운다.
    void Run(NetStepSubsystem& steps, const NetControlLayout& layout, const NetSchemaTable& schemas,
             NetStepContext step, NetReferenceCodec& references, NetInputPieces& inputs) noexcept;

    // 지금 돌리는 구성원의 수다.
    usize Count() const noexcept {
        return group_.Count();
    }

private:
    struct Member {
        ObjectHandle object;
        NetControlMember told{};

        friend bool operator==(const Member&, const Member&) noexcept = default;
    };

    void Sync(const NetStepSubsystem& steps, const NetControlLayout& layout,
              const NetSchemaTable& schemas, NetReferenceCodec& references) noexcept;

    // group_의 구성원과 차례가 같다.
    Member members_[NetMaxInputMembers];
    NetInputGroup group_;
};

} // namespace rocks::net
