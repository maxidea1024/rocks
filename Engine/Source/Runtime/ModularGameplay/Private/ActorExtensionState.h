#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringBuilder.h>
#include <Meta/TypeSchema.h>
#include <ModularGameplay/ActorExtensionTypes.h>
#include <Object/ObjectHandle.h>
#include <World/WorldTypes.h>

namespace rocks {

class TypeRegistry;

namespace detail {

// 같은 (수신 클래스, 컴포넌트 클래스)의 요청이다.
struct ComponentRequest {
    TypeId componentClass;
    // 이 요청이 살아 있는 동안의 고유 번호다. 놓였다가 다시 생긴 요청과 가른다.
    uint64 serial = 0;
    uint32 count = 0;
    ComponentRequestFlags flags = ComponentRequestFlags::None;
};

// 등록된 처리기다. 도는 쪽이 함께 쥐므로 처리기 안에서 등록을 풀어도 된다.
struct ExtensionHandlerEntry {
    ExtensionHandlerEntry(uint64 number, ExtensionHandler&& function) noexcept
        : handler(Move(function)), serial(number) {
    }

    ExtensionHandler handler;
    uint64 serial;
    bool removed = false;
};

// 수신 클래스 하나의 요청과 처리기다(등록 순서).
struct ReceiverClass {
    explicit ReceiverClass(Allocator& allocator) noexcept
        : requests(allocator), handlers(allocator) {
    }

    bool IsEmpty() const noexcept {
        return requests.IsEmpty() && handlers.IsEmpty();
    }

    Array<ComponentRequest> requests;
    Array<SharedPtr<ExtensionHandlerEntry>> handlers;
};

// 요청이 만든 컴포넌트다.
struct CreatedComponent {
    ObjectHandle component;
    TypeId receiverClass;
    TypeId componentClass;
};

// 수신 Actor 하나다.
struct ExtensionReceiver {
    explicit ExtensionReceiver(Allocator& allocator) noexcept : created(allocator) {
    }

    Array<CreatedComponent> created;
    TypeId actorClass;
    // 수신을 시작한 순번이다. 그만뒀다가 다시 시작한 것과 가르고, 목록을 도는 순서를 정한다.
    uint64 serial = 0;
    // 재생성으로 끝난 Actor의 기록이다. 새 Actor의 AddReceiver가 이어받는다.
    bool regenerating = false;
};

// ActorExtensionSubsystem의 상태다(Docs/Design/ModularGameplay 3장). handle이 약하게 쥔다. 게임
// 코드를 부르는 자리마다 목록이 바뀔 수 있어, 도는 쪽은 복사한 번호로 항목을 다시 찾는다.
class ActorExtensionState {
public:
    ActorExtensionState(TypeRegistry& types, Allocator& allocator) noexcept;

    Result<void> OpenWorld(World& world) noexcept;
    void CloseWorld(World& world) noexcept;

    Result<void> AddReceiver(World& world, ObjectHandle actor) noexcept;
    Result<void> RemoveReceiver(World& world, ObjectHandle actor) noexcept;
    bool IsReceiver(ObjectHandle actor) const noexcept;

    Result<void> AddRequest(TypeId receiverClass, TypeId componentClass,
                            ComponentRequestFlags flags) noexcept;
    void ReleaseRequest(TypeId receiverClass, TypeId componentClass) noexcept;

    // 등록 번호를 돌려준다.
    Result<uint64> AddHandler(TypeId receiverClass, ExtensionHandler&& handler) noexcept;
    void ReleaseHandler(TypeId receiverClass, uint64 serial) noexcept;

    Result<void> SendEvent(World& world, ObjectHandle actor, tags::TagId event) noexcept;

    Result<void> Describe(StringBuilderBase& text) const noexcept;

private:
    // 도는 동안 한 수신 Actor를 가리킨다.
    struct ReceiverKey {
        ObjectHandle actor;
        uint64 serial = 0;
    };

    // actorClass부터 Actor 바로 아래까지의 클래스다(파생 먼저).
    Result<void> ReadClassChain(TypeId actorClass, Array<TypeId>& out) const noexcept;
    Result<void> CheckReceiverClass(TypeId receiverClass) const noexcept;
    bool IsReceiving(const ReceiverKey& key) const noexcept;
    ComponentRequest* FindRequest(TypeId receiverClass, TypeId componentClass) noexcept;
    // 항목이 비었으면 지운다.
    void DropEmptyClass(TypeId receiverClass) noexcept;
    // receiverClass(빈 값이면 모두)의 수신 Actor를 수신 순서로 모은다. 사라진 Actor는 버린다.
    Result<void> CollectReceivers(TypeId receiverClass, Array<ReceiverKey>& out) noexcept;
    // RemoveReceiver 없이 사라진 Actor의 기록을 버린다.
    void PruneReceivers() noexcept;

    // 그 클래스 단계의 요청을 등록 순서로 붙인다.
    void AttachRequests(const ReceiverKey& key, TypeId receiverClass) noexcept;
    void Attach(const ReceiverKey& key, TypeId receiverClass,
                const ComponentRequest& request) noexcept;
    // flags 때문에 만들지 않는지다.
    Result<bool> IsAlreadyCovered(ObjectHandle actor, const ComponentRequest& request) noexcept;
    Result<void> AttachToRoot(ObjectHandle actor, ObjectHandle component) noexcept;
    void ForgetCreated(ObjectHandle actor, ObjectHandle component) noexcept;
    // 재생성하는 사이에 요청이 사라진 컴포넌트를 지운다.
    void DropReleasedComponents(ObjectHandle actor) noexcept;
    void DestroyCreated(ObjectHandle actor, ObjectHandle component) noexcept;

    // 그 클래스의 처리기를 등록 순서로 부른다. receiving이 있으면 그 Actor가 수신을 그만두는 때
    // 멈춘다.
    Result<void> Deliver(TypeId receiverClass, ObjectHandle actor, tags::TagId event,
                         const ReceiverKey* receiving) noexcept;
    // Deliver와 같고 실패를 로그로 남긴다(수신 시작과 끝은 알림 때문에 실패하지 않는다).
    void Announce(TypeId receiverClass, ObjectHandle actor, tags::TagId event,
                  const ReceiverKey* receiving) noexcept;
    // 처리기 하나를 부른다. 깊이를 넘었으면 부르지 않고 거짓이다.
    bool Invoke(ExtensionHandlerEntry& entry, ObjectHandle actor, tags::TagId event) noexcept;

    static uint32 RemapHandles(void* owner, ActorRegenerationRemap remap, void* user) noexcept;
    Result<void> AppendTypeName(StringBuilderBase& text, TypeId type) const noexcept;

    TypeRegistry& types_;
    Allocator& allocator_;
    World* world_ = nullptr;
    HashMap<TypeId, ReceiverClass> classes_;
    HashMap<ObjectHandle, ExtensionReceiver> receivers_;
    uint64 nextSerial_ = 1;
    // 수신 Actor가 이만큼 되면 사라진 것을 한 번 버린다.
    usize pruneAt_;
    uint32 depth_ = 0;
    // 깊이를 넘었다. 바깥 처리기까지 모두 돌아올 때까지 새 처리기를 부르지 않는다.
    bool tooDeep_ = false;
    bool leakReported_ = false;
};

} // namespace detail
} // namespace rocks
