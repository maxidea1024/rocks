#pragma once

#include <Meta/Annotations.h>
#include <Meta/TypeSchema.h>
#include <NetGame/NetTransform.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>
#include <World/Component.h>

namespace rocks::net {

// component 하나의 켜짐과 보임이다.
struct NetComponentShown {
    bool enabled = true;
    // 아래 둘은 SceneComponent에서만 뜻이 있다.
    bool visible = true;
    bool hiddenInGame = false;

    friend constexpr bool operator==(const NetComponentShown&,
                                     const NetComponentShown&) noexcept = default;
};

// 받는 쪽이 마지막으로 쓴 것이다. 보내지 않는다.
struct NetComponentApplied {
    // follows의 처음 값이다. 받은 값과 언제나 다르다.
    static constexpr uint8 NoFollows = 0xFF;

    ObjectHandle component{};
    uint8 follows = NoFollows;
    uint8 teleports = 0;
    // shown을 쓴 적이 있다.
    bool hasShown = false;
    NetComponentShown shown;
};

// 복제하는 component마다 하나씩 붙어 자리와 보임을 나르는 객체다(Docs/Design/GameNetworking 6.35절,
// UE USceneComponent의 RelativeLocation·AttachParent·bVisible). NetGame이 만들고 놓는다. 게임은
// 만들지도 더하지도 않는다. component를 옮기거나 붙이면 저절로 간다. 켜고 끄는 것은
// Component::SetReplicated와 SceneComponent::SetReplicateTransform이다.
ROCKS_CLASS()
class ROCKS_NETGAME_API NetComponentState final : public Object {
    ROCKS_GENERATED_BODY()

public:
    // declared의 값이다. component를 part로 가리킨다. 표의 자리는 이보다 작다.
    static constexpr uint32 NotDeclared = 256;
    static_assert(MaxClassSubobjects <= NotDeclared);

    explicit NetComponentState(Allocator& allocator) noexcept;
    ~NetComponentState() noexcept;

    // --- 보내는 쪽 ---

    // component가 클래스가 선언한 것이고 복제 부분이 아니면 declaredIndex는 그 표의 자리다.
    // 부분이면 NotDeclared다. 만들 때 한 번 정한다.
    void SetTarget(ObjectHandle component, uint32 declaredIndex) noexcept;
    // 바뀐 것으로 표시한다. 값이 같으면 아무것도 하지 않는다.
    void SetPlacement(const NetPlacement& next) noexcept;
    void SetShown(const NetComponentShown& next) noexcept;

    // SetTarget의 component다. 받는 쪽에서는 null이다.
    ObjectHandle Target() const noexcept {
        return target;
    }

    // --- 받는 쪽 ---

    // 부분인 component다. 선언된 것으로 가리키면 null이다.
    ObjectHandle Part() const noexcept {
        return part.Handle();
    }

    uint32 Declared() const noexcept {
        return declared;
    }

    const NetPlacement& Placement() const noexcept {
        return placement;
    }

    NetComponentShown Shown() const noexcept {
        return NetComponentShown{
            .enabled = enabled, .visible = visible, .hiddenInGame = hiddenInGame};
    }

    NetComponentApplied& Applied() noexcept {
        return applied;
    }

private:
    ROCKS_PROPERTY(Replicated, Transient) WeakObjectRef<Component> part;
    ROCKS_PROPERTY(Replicated, Transient, NetRange = "0..256") uint16 declared = NotDeclared;
    // SceneComponent가 아니거나 Actor의 루트면 None이다. 루트의 자리는 NetTransform이 나른다.
    ROCKS_PROPERTY(Replicated, Transient) NetPlacement placement;
    ROCKS_PROPERTY(Replicated, Transient) bool visible = true;
    ROCKS_PROPERTY(Replicated, Transient) bool hiddenInGame = false;
    // component가 부분이면 뜻이 없다. 자기 필드로 간다.
    ROCKS_PROPERTY(Replicated, Transient) bool enabled = true;
    ROCKS_NATIVE() ObjectHandle target;
    ROCKS_NATIVE() NetComponentApplied applied;
};

} // namespace rocks::net
