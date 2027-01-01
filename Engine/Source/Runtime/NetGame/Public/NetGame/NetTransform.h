#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>
#include <World/Actor.h>
#include <World/SceneComponent.h>

namespace rocks::net {

// NetPlacement의 자리가 무엇을 기준으로 한 값인지다.
ROCKS_ENUM()
enum class NetPlacementMode : uint8 {
    // Actor에 루트가 없다. 받는 쪽은 아무것도 옮기지 않는다.
    None,
    // 월드 값이다.
    World,
    // 부모 socket 기준의 상대 값이다.
    Attached
};

// 부모 Actor의 어느 component에 붙었는지다.
ROCKS_ENUM()
enum class NetPlacementTarget : uint8 {
    Root,
    // 부모와 함께 복제되는 component다(NetPlacement::part).
    Part,
    // 부모가 두 쪽에 처음부터 갖는 component다(NetPlacement::declared).
    Declared
};

// Actor 하나의 자리다(Docs/Design/GameNetworking 6.28절). 멤버를 따로 보내면 상대 위치를 월드
// 위치로 읽는 때가 생기므로 NetSplit을 달지 않는다. NetDelta는 된다: 상대가 이미 가진 멤버만
// 빼므로 받는 쪽에서는 언제나 서버가 가졌던 값 하나로 바뀐다(7.72절).
ROCKS_STRUCT()
struct NetPlacement {
    ROCKS_GENERATED_BODY()

    // 홀수면 클라이언트가 서버의 위치를 따른다. 켜고 끌 때마다 1이 늘고 16에서 0으로 돌아온다.
    ROCKS_PROPERTY(NetRange = "0..15") uint8 follows = 0;
    // 이어지지 않은 이동의 횟수다. 16에서 0으로 돌아온다.
    ROCKS_PROPERTY(NetRange = "0..15") uint8 teleports = 0;
    ROCKS_PROPERTY() NetPlacementMode mode = NetPlacementMode::None;
    // 아래 넷은 Attached에서만 뜻이 있다.
    ROCKS_PROPERTY() NetPlacementTarget target = NetPlacementTarget::Root;
    ROCKS_PROPERTY() WeakObjectRef<Actor> parent;
    ROCKS_PROPERTY() WeakObjectRef<SceneComponent> part;
    // 부모가 처음부터 갖는 component의 자리 번호다. 0이면 없다. 부모가 레벨에 놓였거나 prefab으로
    // 만든 것이면 World::GetPlacedIndex, 아니면 클래스의 subobject 표의 자리에 1을 더한 값이다.
    ROCKS_PROPERTY(NetRange = "0..1023") uint16 declared = 0;
    ROCKS_PROPERTY() Name socket;
    ROCKS_PROPERTY(NetPrecision = 0.1) Vec3d location;
    ROCKS_PROPERTY(NetBits = 10) Quatd rotation;
    ROCKS_PROPERTY(NetQuantize = "Scale") Vec3d scale = Vec3d::One();
    // 루트의 물리 body가 부모 쪽 body에 합쳐졌다.
    ROCKS_PROPERTY() bool welded = false;
    // 부모를 따르지 않는 성분이다: 위치 1, 회전 2, 크기 4.
    ROCKS_PROPERTY(NetRange = "0..7") uint8 absolute = 0;

    static constexpr uint32 MaxDeclared = 1023;
    static constexpr uint32 CounterCount = 16;
    static constexpr uint8 AbsoluteLocation = 1;
    static constexpr uint8 AbsoluteRotation = 2;
    static constexpr uint8 AbsoluteScale = 4;

    constexpr bool Follows() const noexcept {
        return (follows & 1) != 0;
    }

    static constexpr uint8 NextCount(uint8 count) noexcept {
        return static_cast<uint8>((count + 1) % CounterCount);
    }

    // 붙은 곳을 지운다.
    void ClearParent() noexcept {
        target = NetPlacementTarget::Root;
        parent = WeakObjectRef<Actor>();
        part = WeakObjectRef<SceneComponent>();
        declared = 0;
        socket = Name{};
        welded = false;
    }

    friend bool operator==(const NetPlacement& left, const NetPlacement& right) noexcept {
        return left.follows == right.follows && left.teleports == right.teleports &&
               left.mode == right.mode && left.target == right.target &&
               left.parent.Handle() == right.parent.Handle() &&
               left.part.Handle() == right.part.Handle() && left.declared == right.declared &&
               left.socket == right.socket && left.location == right.location &&
               left.rotation == right.rotation && left.scale == right.scale &&
               left.welded == right.welded && left.absolute == right.absolute;
    }
};

// 붙은 채로 복제를 끝낸 Actor의 월드 자리다.
ROCKS_STRUCT()
struct NetFinalPlace {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(NetPrecision = 0.1) Vec3d location;
    ROCKS_PROPERTY(NetBits = 10) Quatd rotation;
    ROCKS_PROPERTY(NetQuantize = "Scale") Vec3d scale = Vec3d::One();
};

// 복제하는 Actor마다 하나씩 붙어 위치와 붙은 부모를 나르는 객체다(Docs/Design/GameNetworking 6d장,
// UE AActor::ReplicatedMovement·AttachmentReplication). NetGame이 만들고 놓는다. 게임은 만들지도
// 더하지도 않는다. Actor를 옮기거나 붙이면 저절로 가고, 끄는 것은 Actor::SetReplicateTransform이다.
ROCKS_CLASS()
class ROCKS_NETGAME_API NetTransform final : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit NetTransform(Allocator& allocator) noexcept;
    ~NetTransform() noexcept;

    // 바뀐 것으로 표시한다. 값이 같으면 아무것도 하지 않는다.
    void SetPlacement(const NetPlacement& next) noexcept;
    void SetVelocity(const Vec3d& next) noexcept;
    // 오류: OutOfMemory(바뀌지 않는다).
    Result<void> SetFinalPlace(const NetFinalPlace& place) noexcept;

    const NetPlacement& Placement() const noexcept {
        return placement;
    }

    const Vec3d& Velocity() const noexcept {
        return velocity;
    }

    // 끝낸 Actor가 아니면 null이다. 끝냈어도 비어 있을 수 있다.
    const NetFinalPlace* FinalPlace() const noexcept {
        return finalPlace.IsEmpty() ? nullptr : &finalPlace[0];
    }

private:
    ROCKS_PROPERTY(Replicated, Transient, NetDelta) NetPlacement placement;
    // 서버의 Actor::Velocity()다(cm/s).
    ROCKS_PROPERTY(Replicated, Transient, NetPrecision = 1) Vec3d velocity;
    // 많아야 하나다. 붙은 채 끝냈을 때만 있다. 부모가 끝내 오지 않는 받는 쪽이 쓴다.
    ROCKS_PROPERTY(Replicated, Transient, NetMaxCount = 1) Array<NetFinalPlace> finalPlace;
};

} // namespace rocks::net
