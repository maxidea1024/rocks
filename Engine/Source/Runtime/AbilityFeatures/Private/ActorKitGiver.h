#pragma once

#include "ActorKitGrant.h"
#include "OwedKit.h"

#include <Abilities/AbilityTemplateLease.h>
#include <AbilityFeatures/GameFeatureAbilityEntry.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringView.h>
#include <ModularGameplay/ExtensionHandlerHandle.h>
#include <Object/ObjectHandle.h>
#include <Tags/TagId.h>
#include <World/WorldTypes.h>

namespace rocks {

class GameFeatureInstance;
class World;

namespace detail {

// GameFeatureActionAddAbilities의 항목 하나를 World 하나에서
// 맡는다(Docs/Design/Abilities 11.2.2절). 수신 Actor가 오가는 것을 듣고 AbilityKit을 주고 거둔다.
//
// 주고 거두는 동안 게임 코드가 Actor를 내보내거나 World를 없앨 수 있다. 그래서 부르고 난 뒤에는 늘
// IsOpen과 grants_를 다시 본다.
class ActorKitGiver final : public EnableSharedFromThis<ActorKitGiver> {
public:
    // feature와 entry는 이 객체를 Close할 때까지 산다. index는 진단에 적는 항목의 순번이다.
    ActorKitGiver(GameFeatureInstance& instance, World& world, StringView feature,
                  const GameFeatureAbilityEntry& entry, usize index, Allocator& allocator) noexcept
        : allocator_(allocator), instance_(instance), world_(world), entry_(entry),
          feature_(feature), index_(index), leases_(allocator), grants_(allocator),
          owed_(allocator) {
    }

    // 듣기 시작한다. 이미 있는 수신 Actor는 이 안에서 받는다. 실패하면 준 것이 없다. 오류: 게임
    // 코드가 World를 없앴으면 Cancelled, 처리기를 더하지 못한 까닭, 할당 실패.
    Result<void> Open() noexcept;
    // 준 것을 모두 거두고 그만 듣는다. 끝난 World여도 된다. 여러 번 불러도 된다.
    void Close() noexcept;

    // 그 자리에서 하지 못한 일을 이어서 한다: 거두지 못한 것을 거두고, 덜 준 것을 마저 주고, 새
    // 객체가 된 컴포넌트에 다시 준다. 프레임마다 부른다.
    void Continue() noexcept;

    // 맡은 World인지다.
    bool IsFor(const World& world) const noexcept {
        return &world_ == &world;
    }

private:
    // 이보다 적으면 사라진 Actor의 기록을 찾아보지 않는다.
    static constexpr usize MinPruneCount = 16;

    // 게임 코드가 World를 없애지 않았는지다. 거짓이면 world_를 읽지 않는다.
    bool HasWorld() const noexcept;
    // World가 그대로 있고 Close하지 않았는지다.
    bool IsOpen() const noexcept {
        return !isClosed_ && HasWorld();
    }

    void ReadKits() noexcept;

    void OnActorEvent(ObjectHandle actor, tags::TagId event) noexcept;
    // actor에 준다. 이미 같은 컴포넌트에 주었으면 아무 일도 하지 않는다. isReady면 능력 컴포넌트가
    // 있어야 할 때다.
    void Give(ObjectHandle actor, bool isReady) noexcept;
    // 사라졌거나 능력 컴포넌트를 놓은 Actor가 component로 받아 둔 것을 actor가 이어 갖는다. 예:
    // PlayerState의 능력을 쓰던 Pawn이 죽고 새 Pawn이 왔다. record는 actor의 비어 있는 기록이다.
    void TakeOver(ObjectHandle actor, ActorKitGrant& record) noexcept;
    // 그런 Actor가 더 있으면 나머지가 받아 둔 것은 거둔다. 게임 코드를 부른다.
    void TakeFromOthers(ObjectHandle actor, uint64 serial) noexcept;
    // actor 말고, 떠난 Actor가 component로 받아 둔 기록 하나의 주인이다. 없으면 빈 handle이다.
    ObjectHandle FindLeft(ObjectHandle actor, ObjectHandle component) noexcept;
    // component가 받은 것이 actor의 것이 아니게 되었는지다.
    bool HasLeft(ObjectHandle actor, ObjectHandle component) const noexcept;
    // serial의 기록에 적으며, 아직 주지 않은 것을 준다. 지금 받을 수 없는 컴포넌트면 Continue가
    // 이어서 준다.
    void GiveKits(ObjectHandle actor, uint64 serial) noexcept;
    // actor에 준 것을 거둔다. 없으면 아무 일도 하지 않는다.
    void Take(ObjectHandle actor) noexcept;
    // 지금 뺄 수 없는 컴포넌트면 owed_에 적고 Continue가 다시 한다.
    void RemoveKit(ObjectHandle actor, const AbilityKitHandle& kit) noexcept;
    void RemoveOwed() noexcept;
    // 덜 준 것과 다시 줄 것을 처음 준 순서로 준다.
    void GiveRemaining() noexcept;
    // serial의 기록이다. 그사이 거두었으면 null이다.
    ActorKitGrant* FindGrant(ObjectHandle actor, uint64 serial) noexcept;
    // 수신을 그만두지 않고 사라진 Actor의 기록을 버린다. 가끔 부른다.
    void PruneGrants() noexcept;

    // World가 객체를 새것으로 바꾸는 가운데 부른다. 게임 코드를 부를 수 없다.
    static uint32 RemapHandles(void* owner, ActorRegenerationRemap remap, void* user) noexcept;
    uint32 Remap(ActorRegenerationRemap remap, void* user) noexcept;

    Allocator& allocator_;
    GameFeatureInstance& instance_;
    World& world_;
    const GameFeatureAbilityEntry& entry_;
    StringView feature_;
    usize index_ = 0;
    // World가 열려 있는 동안 AbilityKit의 사본을 메모리에 둔다.
    Array<AbilityTemplateLease> leases_;
    ExtensionHandlerHandle handler_;
    HashMap<ObjectHandle, ActorKitGrant> grants_;
    Array<OwedKit> owed_;
    uint64 lastSerial_ = 0;
    usize pruneAt_ = MinPruneCount;
    bool isClosed_ = false;
    bool isListening_ = false;
    // Continue가 할 일이 있다.
    bool hasPending_ = false;
};

} // namespace detail
} // namespace rocks
