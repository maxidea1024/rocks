#pragma once

#include "NetPlacementSource.h"

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <NetReplication/NetKeptValues.h>
#include <NetReplication/NetTouch.h>
#include <World/PlacedNetActors.h>

namespace rocks::net {

class NetComponentWriter;
class NetReplicatedTypes;

// 레벨에 놓인 Actor가 저장된 그대로인지에 대한 답이다.
struct NetPlacedJudgement {
    NetTouch touch = NetTouch::None;
    // touch가 Value면 그 부분과 필드의 schema 번호다.
    uint32 part = 0;
    uint32 field = NetKeptValues::AnyField;
};

// 클라이언트에서 저장된 값과 달라진 것이다.
struct NetPlacedChange {
    NetTouch touch = NetTouch::None;
    // 달라진 Actor나 component다.
    ObjectHandle object{};
    // touch가 Value일 때만 있다. fieldName은 NetPlacedValues가 있는 동안 유효하다.
    uint32 field = NetKeptValues::AnyField;
    StringView fieldName{};
};

// 레벨에 놓인 Actor 하나를 게임의 hook이 돌기 전의 값으로 담아 두고, 등록한 뒤 첫 송신 패스 앞에서
// 그대로인지 가린다(Docs/Design/GameNetworking 6.55절). 그대로면 클라이언트가 로드한 것과 같으므로
// 보내지 않는다. 담는 것은 NetPlacementWriter와 NetComponentWriter가 읽는 값 전부와 복제 필드다.
// 게임 스레드에서만 쓴다.
//
// 사용 예:
//   kept.TryKeep(world, types, actor, world.SavedNetParts(actor)); // ActorNoticeKind::Placed
//   ...
//   // 배치와 상태를 쓴 뒤, BeginPass 앞
//   const NetPlacedJudgement now = kept.Judge(world, types, replication, components, object);
//   replication.SetFirstTouch(object, now.touch, now.part, now.field);
class NetPlacedValues {
public:
    NetPlacedValues() noexcept;
    NetPlacedValues(const NetPlacedValues&) = delete;
    NetPlacedValues& operator=(const NetPlacedValues&) = delete;

    // 한 번 부른다. 실패하면 버린다. 오류: OutOfMemory, 객체를 읽지 못한 오류.
    Result<void> TryKeep(World& world, NetReplicatedTypes& types, ObjectHandle actor,
                         Span<const PlacedNetPart> saved) noexcept;

    // 담은 뒤에 저장된 연결이 복제 필드를 채웠다. 게임이 곧바로 비우면 담은 값과 같아 보이지만,
    // 같은 연결을 가진 클라이언트는 채운 채로 있다. 그래서 언제나 보낸다.
    void MarkLinked() noexcept {
        linked_ = true;
    }

    // object는 담은 Actor의 등록이다.
    NetPlacedJudgement Judge(World& world, NetReplicatedTypes& types,
                             const NetServerReplication& replication,
                             const NetComponentWriter& components,
                             NetObjectId object) const noexcept;

    // 받는 쪽이 쓴다. 담은 뒤에 이쪽에서 달라진 것마다 visit을 한 번 부른다. 메모리가 없어 견주지
    // 못한 것과 이미 없어진 것은 달라진 것으로 치지 않는다.
    void VisitLocalChanges(World& world, NetReplicatedTypes& types,
                           void (*visit)(void* user, const NetPlacedChange& change) noexcept,
                           void* user) const noexcept;

private:
    struct KeptComponent {
        explicit KeptComponent(Allocator& allocator) noexcept : socket(allocator) {
        }

        ObjectHandle component{};
        NetComponentValues values;
        String socket;
        bool replicated = false; // Component::IsReplicated
        bool ownFields = false;  // 자기 필드로 가는 부분이다
    };

    Result<void> KeepComponent(World& world, ObjectHandle component, bool ownFields) noexcept;
    const KeptComponent* Find(ObjectHandle component) const noexcept;
    NetTouch JudgeActor(World& world, ObjectHandle transform) const noexcept;
    // placement는 그 자리를 나르는 값이다. 모드가 None이면 자리를 견주지 않는다.
    NetTouch JudgeComponent(World& world, const KeptComponent& kept,
                            const NetPlacement& placement) const noexcept;
    // 보내는 값이 component와 바로 위의 부모만으로 정해지는지다. 아니면 견주지 않은 것의 자리가
    // 섞여 있다.
    static bool IsDirect(World& world, ObjectHandle parent, const NetPlacement& placement) noexcept;

    ObjectHandle actor_{};
    ObjectHandle root_{};
    bool follows_ = false; // ActorReplication::replicateTransform
    bool linked_ = false;  // MarkLinked
    // 루트와, 복제하는 component다.
    Array<KeptComponent> components_;
    // Actor와, 자기 복제 필드가 있는 component다.
    Array<NetKeptValues> fields_;
};

} // namespace rocks::net
