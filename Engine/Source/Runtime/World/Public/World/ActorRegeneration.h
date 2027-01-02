#pragma once

#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Text/String.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectOrigin.h>
#include <World/ActorPlacement.h>
#include <World/ActorReplication.h>
#include <World/ComponentAnchorFrame.h>
#include <World/WorldTypes.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Memory/UniquePtr.h>
#include <Object/DetachedPath.h>
#include <Object/EditObjects.h>
#endif

// Actor 재생성 기록이다(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.38절 EI6c3 — 스크립트 클래스
// 모양이 바뀐 hot reload(R3)가 옛 instance를 새 revision의 새 Actor로 바꿀 때, UE
// FActorReplacementHelper·ReplaceActorHelper 대응). World::CaptureActorRegeneration이 채우고
// SpawnActorForRegeneration·RestoreActorRegeneration이 쓴다.
namespace rocks {

// 부착 부모가 새 revision에 없을 때 붙어 있던 component를 둘 자리다(Docs/Design/Prefab/
// 39-VanishedSubobjects.ko.md 16.46.5절 — 닫고 다시 연 레벨과 같은 규칙). 부모를 가졌던 Actor의 새
// root에 월드 자리를 지키며 붙이고, 그럴 수 없으면 떼어 world에 둔다.
struct LostParentPlacement {
    // 부모를 가졌던 Actor와 그 root다. 부모가 없었으면 null이다.
    ObjectHandle actor;
    ObjectHandle root;
    // root 기준의 상대 값과 월드 값이다. 절대 성분은 둘 다 저장된 값 그대로다.
    Transform relative;
    Transform world;
    // 부모가 root 자신이었는지다(socket도 잇는다).
    bool keepSocket = false;
};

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
    LostParentPlacement lost;
};

// 재생성 쓰기의 엔진 필드 결과다(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.52절 c5b-D6·32.56절
// c5b2-D2). written은 옮긴 필드 수, dropped는 버린 필드 수(새 객체가 없는 부분 — 짝 없는 선언
// subobject, 새 타입에 같은 FieldId 필드가 없거나 모양이 다름, 참조 대상이 재생성되지 않고 끝남,
// 분리할 수 없는 모양), lost는 쓰기 실패로 잃은 필드 수다.
struct ActorRegenerationFieldOutcome {
    uint32 written = 0;
    uint32 dropped = 0;
    uint32 lost = 0;
};

#if ROCKS_WITH_EDITOR_DATA
// 옮길 엔진 필드 하나의 모양이다(쓰기 때 새 타입의 같은 FieldId 필드와 비교한다 — 32.52절 c5b-D2).
struct ActorRegenerationFieldShape {
    Guid id;
    FieldKind kind = FieldKind::Value;
    ValueType value{};
    ValueType element{};
    ValueType key{};
    uint32 maxElements = 0;
};

// 재생성 묶음 객체 하나(Actor 또는 그 선언 subobject)에서 분리한 엔진 필드다(32.52절 c5b-D3 —
// 값 상자는 CaptureUndoValue, 강한 참조 필드는 CaptureUndoReferences). 상자는 이동할 수 없어 따로
// 할당한다. 이동만 된다.
struct ActorRegenerationFields {
    explicit ActorRegenerationFields(Allocator& allocator) noexcept
        : valueShapes(allocator), values(allocator), referenceShapes(allocator),
          references(allocator) {
    }

    ActorRegenerationFields(ActorRegenerationFields&&) noexcept = default;
    ActorRegenerationFields& operator=(ActorRegenerationFields&&) noexcept = default;
    ActorRegenerationFields(const ActorRegenerationFields&) = delete;
    ActorRegenerationFields& operator=(const ActorRegenerationFields&) = delete;

    // 옛 객체다(쓰기는 재생성 remap이 돌려준 새 객체에).
    ObjectHandle object;
    // 값 필드의 모양과 상자다(같은 순서).
    Array<ActorRegenerationFieldShape> valueShapes;
    Array<UniquePtr<DetachedValue>> values;
    // 강한 참조 필드의 모양과 기록이다(같은 순서).
    Array<ActorRegenerationFieldShape> referenceShapes;
    Array<UniquePtr<UndoReferenceValue>> references;
};
#endif

// 옛 Actor 하나의 재생성 기록이다. 소유 스레드 전용이고 복사할 수 없다(이동은 된다).
//
// 사용 예(ScriptWorld 재생성 관찰자):
//   ActorRegenerationRecord record(allocator);
//   if (auto captured = world.CaptureActorRegeneration(actor, record); !captured) { ... }
struct ActorRegenerationRecord {
    // 서버에서 받은 자식 Actor와, 그것을 이은 옛 ChildActorComponent다.
    struct ReceivedChild {
        ObjectHandle component;
        ObjectHandle child;
    };

    explicit ActorRegenerationRecord(Allocator& allocator) noexcept
        : parentSocket(allocator), children(allocator), receivedChildren(allocator)
#if ROCKS_WITH_EDITOR_DATA
          ,
          fields(allocator)
#endif
    {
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
        replication = {};
        root = {};
        rootRelative = Transform();
        parent = {};
        parentSocket.Clear();
        parentIndex = 0;
        lostParent = {};
        children.Clear();
        receivedChildren.Clear();
        rootAnchored = false;
        rootAnchor = Transform();
        rootAnchorFrame = ComponentAnchorFrame();
#if ROCKS_WITH_EDITOR_DATA
        fields.Clear();
        unrecordedFields = 0;
#endif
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
    // 복제 설정이다. 편집 데이터가 있는 빌드는 엔진 필드(fields)로 옮기므로 쓰지 않는다.
    ActorReplication replication;
    // 옛 root component와 그 상대 transform이다(root가 없으면 null).
    ObjectHandle root;
    Transform rootRelative;
    // root의 부모 component(다른 Actor — 없으면 null), socket, 부모 자식 목록 안 자리다.
    ObjectHandle parent;
    String parentSocket;
    usize parentIndex = 0;
    // 그 부모가 새 revision에 없을 때의 자리다.
    LostParentPlacement lostParent;
    // 이 Actor의 component에 붙은 다른 Actor의 component다(부모 component 순서, 자식 목록 순서).
    Array<ActorChildAttachment> children;
    // 새 component에 다시 이을 받은 자식이다(Docs/Design/EngineRuntime 47.15절).
    Array<ReceivedChild> receivedChildren;
    // 옛 root의 앵커와 앵커 frame이다(추적 prefab 인스턴스 원점 —
    // Docs/Design/Prefab 14.6절·15.27절, ScriptRuntime 32장 32.75절 c6a-D3). rootAnchored가
    // 거짓이면 앵커가 없었다.
    bool rootAnchored = false;
    Transform rootAnchor;
    ComponentAnchorFrame rootAnchorFrame;
#if ROCKS_WITH_EDITOR_DATA
    // Actor와 그 선언 subobject(너비 우선)의 옮길 엔진 필드다(값이 기준과 다른 필드만 — 32.52절
    // c5b-D2, 옮길 필드가 없는 객체는 빠진다). unrecordedFields는 분리할 수 없는 모양(강한 참조를
    // 담은 struct 등)이라 버린 필드 수다.
    Array<ActorRegenerationFields> fields;
    uint32 unrecordedFields = 0;
#endif
};

// 실행 중 더한 component 하나의 재생성 기록이다(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.54절
// c5c-D2 — UE FBlueprintCompileReinstancer::ReplaceObjectHelper의 component 단독 교체 대응).
// World::CaptureComponentRegeneration이 채우고 AddComponentForRegeneration·
// RestoreComponentRegeneration이 쓴다. 소유 스레드 전용이고 복사할 수 없다(이동은 된다).
//
// 사용 예(ScriptWorld 재생성 처리기):
//   ComponentRegenerationRecord record(allocator);
//   if (auto captured = world.CaptureComponentRegeneration(component, record); !captured) { ... }
struct ComponentRegenerationRecord {
    explicit ComponentRegenerationRecord(Allocator& allocator) noexcept
        : name(allocator), parentSocket(allocator), children(allocator)
#if ROCKS_WITH_EDITOR_DATA
          ,
          fields(allocator)
#endif
    {
    }

    ComponentRegenerationRecord(ComponentRegenerationRecord&&) noexcept = default;
    ComponentRegenerationRecord& operator=(ComponentRegenerationRecord&&) noexcept = default;
    ComponentRegenerationRecord(const ComponentRegenerationRecord&) = delete;
    ComponentRegenerationRecord& operator=(const ComponentRegenerationRecord&) = delete;

    // 처음 상태로 비운다(할당은 놓지 않는다).
    void Clear() noexcept {
        component = {};
        type = {};
        actor = {};
        name.Clear();
        origin = ObjectOrigin::Default;
        anchored = false;
        anchor = Transform();
        anchorFrame = ComponentAnchorFrame();
        position = 0;
        netReceived = false;
        movedByServer = false;
        transformTracking = ComponentTransformTracking::None;
        enabled = true;
        root = false;
        scene = false;
        parent = {};
        parentSocket.Clear();
        relative = Transform();
        parentIndex = 0;
        lostParent = {};
        children.Clear();
        receivedChild = {};
#if ROCKS_WITH_EDITOR_DATA
        fields.Clear();
        unrecordedFields = 0;
#endif
    }

    // 옛 component와 그 등록 타입, 소유 Actor와 그 component 목록 안 자리다.
    ObjectHandle component;
    TypeId type;
    ObjectHandle actor;
    usize position = 0;
    // 옛 이름과 생성 출처다(편집 World의 이름은 저장 값이고 prefab override 경로가 쓴다 — 32.75절
    // c6a-D5). AddComponentForRegeneration이 같은 이름·출처로 만든다.
    String name;
    ObjectOrigin origin = ObjectOrigin::Default;
    // 앵커와 앵커 frame이다(anchored가 거짓이면 없었다 — c6a-D3).
    bool anchored = false;
    Transform anchor;
    ComponentAnchorFrame anchorFrame;
    // 서버에서 받았는지, 서버가 배치를 정했는지, World가 적던 범위다(Docs/Design/GameNetworking
    // 6.35절). 같은 Actor에 다시 만들 때만 잇는다.
    bool netReceived = false;
    bool movedByServer = false;
    ComponentTransformTracking transformTracking = ComponentTransformTracking::None;
    // 켜짐과 소유 Actor의 root였는지다.
    bool enabled = true;
    bool root = false;
    // SceneComponent였는지, 그때의 부착 부모(어느 Actor든 — 없으면 null)·socket·상대 transform·부모
    // 자식 목록 안 자리다.
    bool scene = false;
    ObjectHandle parent;
    String parentSocket;
    Transform relative;
    usize parentIndex = 0;
    // 그 부모가 새 revision에 없을 때의 자리다.
    LostParentPlacement lostParent;
    // 이 component에 붙은 component 전부다(같은 Actor 것 포함 — 자식 목록 순서).
    Array<ActorChildAttachment> children;
    // 이 component에 이은, 서버에서 받은 자식 Actor다(없으면 null).
    ObjectHandle receivedChild;
#if ROCKS_WITH_EDITOR_DATA
    // 이 component와 그 선언 subobject(너비 우선)의 옮길 엔진 필드다(32.52절 — Actor 기록과 같다).
    Array<ActorRegenerationFields> fields;
    uint32 unrecordedFields = 0;
#endif
};

} // namespace rocks
