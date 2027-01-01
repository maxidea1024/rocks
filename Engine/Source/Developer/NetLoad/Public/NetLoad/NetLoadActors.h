#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Gameplay/Pawn.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <World/Actor.h>
#include <World/SceneComponent.h>

// 부하 장면의 복제 타입이다(Docs/Design/GameNetworking 7.34절).
namespace rocks::net {

// 장면을 채우는 Actor다. 위치와 값 넷을 복제하고 거리로 거른다.
ROCKS_CLASS()
class NetLoadActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit NetLoadActor(Allocator& allocator) noexcept : Actor(allocator) {
        PrimaryReplication().enabled = true;
    }

    // 처음 값이다. 만든 프레임에 정하면 처음 상태로 간다.
    void SetStart(float newEnergy, int32 newMode, Name newTitle) noexcept;
    void SetHealth(float value) noexcept;

    ROCKS_PROPERTY(Subobject, Root) ObjectRef<SceneComponent> base;
    ROCKS_PROPERTY(Replicated) float health = 100.0F;
    ROCKS_PROPERTY(Replicated) float energy = 0.0F;
    ROCKS_PROPERTY(Replicated) int32 mode = 0;
    ROCKS_PROPERTY(Replicated) Name title;
};

// 포탑이 도는 탈것이다. 둘째 component의 자리도 복제한다. Mixed 장면이 쓴다.
ROCKS_CLASS()
class NetLoadCarrier final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit NetLoadCarrier(Allocator& allocator) noexcept : Actor(allocator) {
        PrimaryReplication().enabled = true;
    }

    ROCKS_PROPERTY(Subobject, Root) ObjectRef<SceneComponent> base;
    ROCKS_PROPERTY(Subobject, AttachParent = "base") ObjectRef<SceneComponent> turret;
};

// 접속자의 Pawn이다. 이 자리의 둘레가 그 접속자에게 간다. 받는 봇은 RPC를 돌리지 않는다.
ROCKS_CLASS()
class NetLoadPawn : public Pawn {
    ROCKS_GENERATED_BODY()

public:
    explicit NetLoadPawn(Allocator& allocator) noexcept : Pawn(allocator) {
        PrimaryReplication().enabled = true;
    }

    ROCKS_FUNCTION(Rpc = "OwnerClient", Reliable) void Tell(int32 value) noexcept {
        (void)value;
    }
    ROCKS_RPC_SENDER(SendTell, NetLoadPawn::Tell)

    ROCKS_FUNCTION(Rpc = "OwnerClient", Unreliable) void Show(int32 value) noexcept {
        (void)value;
    }
    ROCKS_RPC_SENDER(SendShow, NetLoadPawn::Show)

    ROCKS_PROPERTY(Subobject, Root) ObjectRef<SceneComponent> base;
};

// 접속자가 서버를 부르는 Pawn이다. Upstream 장면이 쓴다. 본문이 없어 RPC를 받는 비용만 남는다.
ROCKS_CLASS()
class NetLoadCaller final : public NetLoadPawn {
    ROCKS_GENERATED_BODY()

public:
    explicit NetLoadCaller(Allocator& allocator) noexcept : NetLoadPawn(allocator) {
    }

    ROCKS_FUNCTION(Rpc = "Server", Reliable) void Press(int32 value) noexcept {
        (void)value;
    }
    ROCKS_RPC_SENDER(SendPress, NetLoadCaller::Press)

    ROCKS_FUNCTION(Rpc = "Server", Unreliable) void Aim(int32 value) noexcept {
        (void)value;
    }
    ROCKS_RPC_SENDER(SendAim, NetLoadCaller::Aim)
};

} // namespace rocks::net
