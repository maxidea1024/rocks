#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>
#include <World/Actor.h>
#include <World/SceneComponent.h>

// 자기 복제 필드는 없고 RPC만 있는 타입들이다(Docs/Design/GameNetworking 8.13절 — RPC만 있어도 복제
// 클래스다). 본문은 받은 것을 적어 두고 hook을 부른다.
namespace rocks::world_fixture {

// 본문이 끝나기 전에 불린다. object는 RPC를 받은 객체다. 시험이 끝나면 null로 돌려놓는다.
using RpcHook = void (*)(Object& object, void* user) noexcept;
ROCKS_WORLDTESTFIXTURES_API void SetRpcHook(RpcHook hook, void* user) noexcept;
ROCKS_WORLDTESTFIXTURES_API void CallRpcHook(Object& object) noexcept;

class RpcActor;
class RpcComponent;

// 수명의 어느 자리에서 불렸는지다.
enum class RpcMoment : uint8 {
    Awake,
    Enable,
    Start,
    Destroy, // RpcActor만 부른다
};

// RpcActor와 RpcComponent의 수명 함수 안에서 불린다. 시험이 끝나면 null로 돌려놓는다.
// actor와 component 가운데 하나는 null이다.
using RpcMomentHook = void (*)(RpcActor* actor, RpcComponent* component, RpcMoment moment,
                               void* user) noexcept;
ROCKS_WORLDTESTFIXTURES_API void SetRpcMomentHook(RpcMomentHook hook, void* user) noexcept;
ROCKS_WORLDTESTFIXTURES_API void CallRpcMomentHook(RpcActor* actor, RpcComponent* component,
                                                   RpcMoment moment) noexcept;

ROCKS_CLASS()
class ROCKS_WORLDTESTFIXTURES_API RpcActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit RpcActor(Allocator& allocator) noexcept : Actor(allocator) {
        PrimaryReplication().filter = NetFilterKind::Always;
    }

    ROCKS_FUNCTION(Rpc = "Server", Reliable) void Use(int32 amount) noexcept {
        ++uses;
        lastAmount = amount;
        CallRpcHook(*this);
    }
    ROCKS_RPC_SENDER(SendUse, RpcActor::Use)

    // CanBuy가 거절하면 보낸 접속을 닫는다.
    ROCKS_FUNCTION(Rpc = "Server", Reliable, Validate = "CanBuy") void Buy(int32 amount) noexcept {
        ++buys;
        lastAmount = amount;
        CallRpcHook(*this);
    }
    ROCKS_RPC_SENDER(SendBuy, RpcActor::Buy)

    bool CanBuy(int32 amount) const noexcept {
        return amount <= 10;
    }

    ROCKS_FUNCTION(Rpc = "Server", Unreliable) void Wave() noexcept {
        ++waves;
        CallRpcHook(*this);
    }
    ROCKS_RPC_SENDER(SendWave, RpcActor::Wave)

    ROCKS_FUNCTION(Rpc = "OwnerClient", Reliable) void Tell(int32 amount) noexcept {
        ++tells;
        lastAmount = amount;
        CallRpcHook(*this);
    }
    ROCKS_RPC_SENDER(SendTell, RpcActor::Tell)

    ROCKS_FUNCTION(Rpc = "AllClients", Unreliable) void Flash() noexcept {
        ++flashes;
        CallRpcHook(*this);
    }
    ROCKS_RPC_SENDER(SendFlash, RpcActor::Flash)

    ROCKS_FUNCTION(Rpc = "AllClients", Reliable) void Shout(int32 amount) noexcept {
        ++shouts;
        lastAmount = amount;
        CallRpcHook(*this);
    }
    ROCKS_RPC_SENDER(SendShout, RpcActor::Shout)

    ROCKS_FUNCTION(Rpc = "AllClients", Reliable)
    void Point(WeakObjectRef<Object> other) noexcept {
        ++points;
        pointed = other.Handle();
        CallRpcHook(*this);
    }
    ROCKS_RPC_SENDER(SendPoint, RpcActor::Point)

    // 패킷에 들어가지 않는 크기까지 받는다. bytes는 ByteOf(amount, 자리)로 채운 것이어야 한다.
    ROCKS_FUNCTION(Rpc = "Server", Reliable, NetRateLimit = 10000)
    void Upload(int32 amount,
                ROCKS_PARAMETER(NetMaxCount = 60000) const Array<uint8>& bytes) noexcept {
        ++uploads;
        Take(amount, bytes);
    }
    ROCKS_RPC_SENDER(SendUpload, RpcActor::Upload)

    ROCKS_FUNCTION(Rpc = "AllClients", Reliable)
    void Spread(int32 amount,
                ROCKS_PARAMETER(NetMaxCount = 60000) const Array<uint8>& bytes) noexcept {
        ++spreads;
        Take(amount, bytes);
    }
    ROCKS_RPC_SENDER(SendSpread, RpcActor::Spread)

    static uint8 ByteOf(int32 amount, usize at) noexcept {
        return static_cast<uint8>(static_cast<usize>(amount) * 31 + at * 7 + (at >> 8));
    }

    Result<void> OnAwake() noexcept override {
        CallRpcMomentHook(this, nullptr, RpcMoment::Awake);
        return Result<void>::Success();
    }

    void OnEnable() noexcept override {
        CallRpcMomentHook(this, nullptr, RpcMoment::Enable);
    }

    void OnStart() noexcept override {
        CallRpcMomentHook(this, nullptr, RpcMoment::Start);
    }

    void OnDestroy(EndPlayReason) noexcept override {
        CallRpcMomentHook(this, nullptr, RpcMoment::Destroy);
        if (usesOnDestroy) {
            SendUse(lastAmount);
        }
    }

    ROCKS_NATIVE() bool usesOnDestroy = false;
    ROCKS_NATIVE() uint32 uses = 0;
    ROCKS_NATIVE() uint32 buys = 0;
    ROCKS_NATIVE() uint32 waves = 0;
    ROCKS_NATIVE() uint32 tells = 0;
    ROCKS_NATIVE() uint32 flashes = 0;
    ROCKS_NATIVE() uint32 shouts = 0;
    ROCKS_NATIVE() uint32 points = 0;
    ROCKS_NATIVE() uint32 uploads = 0;
    ROCKS_NATIVE() uint32 spreads = 0;
    ROCKS_NATIVE() uint32 wrongBytes = 0;
    ROCKS_NATIVE() ObjectHandle pointed;
    ROCKS_NATIVE() int32 lastAmount = 0;

private:
    void Take(int32 amount, const Array<uint8>& bytes) noexcept {
        lastAmount = amount;
        for (usize at = 0; at < bytes.Size(); ++at) {
            wrongBytes += bytes[at] == ByteOf(amount, at) ? 0 : 1;
        }

        CallRpcHook(*this);
    }
};

ROCKS_CLASS()
class ROCKS_WORLDTESTFIXTURES_API RpcComponent final : public SceneComponent {
    ROCKS_GENERATED_BODY()

public:
    using SceneComponent::SceneComponent;

    ROCKS_FUNCTION(Rpc = "Server", Reliable) void Press() noexcept {
        ++presses;
        CallRpcHook(*this);
    }
    ROCKS_RPC_SENDER(SendPress, RpcComponent::Press)

    ROCKS_FUNCTION(Rpc = "AllClients", Reliable) void Ring() noexcept {
        ++rings;
        CallRpcHook(*this);
    }
    ROCKS_RPC_SENDER(SendRing, RpcComponent::Ring)

    Result<void> OnAwake() noexcept override {
        CallRpcMomentHook(nullptr, this, RpcMoment::Awake);
        return Result<void>::Success();
    }

    void OnEnable() noexcept override {
        CallRpcMomentHook(nullptr, this, RpcMoment::Enable);
    }

    void OnStart() noexcept override {
        CallRpcMomentHook(nullptr, this, RpcMoment::Start);
    }

    ROCKS_NATIVE() uint32 presses = 0;
    ROCKS_NATIVE() uint32 rings = 0;
};

// Actor와 함께 복제하는 소유 객체다(6.23절).
ROCKS_CLASS()
class ROCKS_WORLDTESTFIXTURES_API RpcItem final : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit RpcItem(Allocator&) noexcept {
    }

    ROCKS_FUNCTION(Rpc = "Server", Reliable) void Drop() noexcept {
        ++drops;
        CallRpcHook(*this);
    }
    ROCKS_RPC_SENDER(SendDrop, RpcItem::Drop)

    ROCKS_FUNCTION(Rpc = "AllClients", Reliable) void Glow() noexcept {
        ++glows;
        CallRpcHook(*this);
    }
    ROCKS_RPC_SENDER(SendGlow, RpcItem::Glow)

    ROCKS_NATIVE() uint32 drops = 0;
    ROCKS_NATIVE() uint32 glows = 0;
};

} // namespace rocks::world_fixture
