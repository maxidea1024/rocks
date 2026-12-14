#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Text/String.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectHandle.h>

// Actor 재생성 기록이다(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.38절 EI6c3 — 스크립트 클래스
// 모양이 바뀐 hot reload(R3)가 옛 instance를 새 revision의 새 Actor로 바꿀 때, UE
// FActorReplacementHelper·ReplaceActorHelper 대응). World::CaptureActorRegeneration이 채우고
// SpawnActorForRegeneration·RestoreActorRegeneration이 쓴다.
namespace rocks {

// 같은 재생성 묶음의 옛 → 새 객체(Actor·component)다. 묶음 밖 객체는 그대로 돌려준다.
using ActorRegenerationRemap = ObjectHandle (*)(void* user, ObjectHandle old) noexcept;

// 재생성하는 Actor의 component에 붙은 다른 Actor의 component 하나다(자식 Actor root 등).
struct ActorChildAttachment {
    explicit ActorChildAttachment(Allocator& allocator) noexcept : socket(allocator) {
    }

    // 붙은 component(다른 Actor 소유)와 그 부모였던 옛 Actor의 component다.
    ObjectHandle child;
    ObjectHandle parent;
    // 부착 socket(없으면 빈 값), 상대 transform, 부모 자식 목록 안 자리다.
    String socket;
    Transform relative;
    usize index = 0;
};

// 옛 Actor 하나의 재생성 기록이다. 소유 스레드 전용이고 복사할 수 없다(이동은 된다).
//
// 사용 예(ScriptWorld 재생성 관찰자):
//   ActorRegenerationRecord record(allocator);
//   if (auto captured = world.CaptureActorRegeneration(actor, record); !captured) { ... }
struct ActorRegenerationRecord {
    explicit ActorRegenerationRecord(Allocator& allocator) noexcept
        : parentSocket(allocator), children(allocator) {
    }

    ActorRegenerationRecord(ActorRegenerationRecord&&) noexcept = default;
    ActorRegenerationRecord& operator=(ActorRegenerationRecord&&) noexcept = default;
    ActorRegenerationRecord(const ActorRegenerationRecord&) = delete;
    ActorRegenerationRecord& operator=(const ActorRegenerationRecord&) = delete;

    // 처음 상태로 비운다(할당은 놓지 않는다).
    void Clear() noexcept {
        actor = {};
        type = {};
        level = {};
        entityGuid = {};
        owner = {};
        instigator = {};
        enabled = true;
        root = {};
        rootRelative = Transform();
        parent = {};
        parentSocket.Clear();
        parentIndex = 0;
        children.Clear();
    }

    // 옛 Actor와 그 등록 타입·소속 Level·영속 Entity ID다.
    ObjectHandle actor;
    TypeId type;
    ObjectHandle level;
    Guid entityGuid;
    // 소유 Actor·원인과 켜짐이다.
    ObjectHandle owner;
    ObjectHandle instigator;
    bool enabled = true;
    // 옛 root component와 그 상대 transform이다(root가 없으면 null).
    ObjectHandle root;
    Transform rootRelative;
    // root의 부모 component(다른 Actor — 없으면 null), socket, 부모 자식 목록 안 자리다.
    ObjectHandle parent;
    String parentSocket;
    usize parentIndex = 0;
    // 이 Actor의 component에 붙은 다른 Actor의 component다(부모 component 순서, 자식 목록 순서).
    Array<ActorChildAttachment> children;
};

} // namespace rocks
