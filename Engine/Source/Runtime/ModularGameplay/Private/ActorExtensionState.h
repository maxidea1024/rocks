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
    // 붙이지 못한 횟수다. 같은 실패를 Actor마다 끝없이 남기지 않는다.
    uint32 failures = 0;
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

// Actor 클래스부터 Actor 바로 아래까지의 클래스다(파생 먼저). 도는 쪽이 함께 쥔다.
struct ActorClassChain {
    explicit ActorClassChain(Allocator& allocator) noexcept : classes(allocator) {
    }

    Array<TypeId> classes;
};

// 도는 동안 한 수신 Actor를 가리킨다.
struct ReceiverKey {
    ObjectHandle actor;
    uint64 serial = 0;
};

// 클래스가 같은 수신 Actor의 목록이다. 요청과 처리기는 맞는 클래스의 목록만 돈다.
struct ActorClassGroup {
    explicit ActorClassGroup(Allocator& allocator) noexcept : receivers(allocator) {
    }

    SharedPtr<ActorClassChain> chain;
    // 수신을 시작한 순서다. 그만둔 자리는 비워 두고(serial 0) 많아지면 모아 없앤다.
    Array<ReceiverKey> receivers;
    usize vacant = 0;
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
    // World가 닫힐 때까지 사라지지 않는다.
    ActorClassGroup* group = nullptr;
    // group의 목록 안 자리다.
    usize index = 0;
    // 수신을 시작한 순번이다. 그만뒀다가 다시 시작한 것과 가르고, 목록을 도는 순서를 정한다.
    uint64 serial = 0;
    // 재생성으로 끝난 Actor의 기록이다. 새 Actor로 옮겨질 때까지 수신하지 않는다.
    bool ended = false;
    // 재생성한 새 Actor로 옮겨졌다. 그 Actor의 다음 AddReceiver는 이어받기다.
    bool resumed = false;
    // 재생성에서 빠진 컴포넌트를 다시 붙이고 그 사이 놓인 요청의 것을 지워야 한다.
    bool unsettled = false;
};

// ActorExtensionSubsystem의 상태다(Docs/Design/ModularGameplay 3장). handle이 약하게 쥔다. 게임
// 코드를 부르는 자리마다 목록이 바뀔 수 있어, 도는 쪽은 복사한 번호로 항목을 다시 찾는다.
class ActorExtensionState {
public:
    ActorExtensionState(TypeRegistry& types, Allocator& allocator) noexcept;

    Result<void> OpenWorld(World& world) noexcept;
    void CloseWorld(World& world) noexcept;

    bool IsAttachedTo(const World& world) const noexcept {
        return world_ == &world;
    }

    // 재생성이 남긴 일을 마친다(프레임마다 World Tick 앞).
    void Settle() noexcept;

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
    enum class RunKind : uint8 {
        // AddReceiver가 단계마다 ReceiverAdded를 보낸다.
        Arriving,
        // RemoveReceiver가 단계마다 ReceiverRemoved를 보낸다. Actor는 이미 목록에 없다.
        Leaving,
        // 게임이 보낸 event다.
        Sent,
    };

    // 한 Actor의 클래스 단계를 도는 중인 event다. 스택에 있고 안쪽 것이 바깥 것을 가리킨다. 도는
    // 중에 풀리거나 등록된 처리기가 어디까지 들었는지를 여기서 안다.
    struct EventRun {
        EventRun(ActorExtensionState& owner, RunKind runKind, const ReceiverKey& receiver,
                 SharedPtr<ActorClassChain> classChain, uint64 serialLimit) noexcept;
        ~EventRun() noexcept;

        EventRun(const EventRun&) = delete;
        EventRun& operator=(const EventRun&) = delete;

        // 그 처리기가 이 실행에서 앞으로 부를 것인지다.
        bool IsStillToCall(TypeId receiverClass, uint64 serial) const noexcept;

        ActorExtensionState& state;
        const EventRun* outer;
        ReceiverKey key;
        SharedPtr<ActorClassChain> chain;
        // 이보다 늦게 등록한 처리기는 부르지 않는다.
        uint64 before;
        // 시작할 때의 worldNumber_다. 처리기가 World를 바꾸면 멈춘다.
        uint64 world;
        usize level = 0;
        // 이 단계에서 마지막으로 부른 처리기다.
        uint64 told = 0;
        RunKind kind;
    };

    // 만들지 못한 Actor다. Settle이 수신 끝을 알린다.
    struct LostReceiver {
        ReceiverKey key;
        SharedPtr<ActorClassChain> chain;
    };

    // --- 수신 Actor(ActorExtensionState.cpp) ---

    Result<SharedPtr<ActorClassChain>> ReadClassChain(TypeId actorClass) const noexcept;
    // actorClass의 목록이다. 없으면 만든다.
    Result<ActorClassGroup*> FindOrAddGroup(TypeId actorClass) noexcept;
    // 목록의 자리를 비운다. 모아 없애기는 CompactGroup이 한다.
    static void Vacate(const ExtensionReceiver& receiver) noexcept;
    void CompactGroup(ActorClassGroup& group) noexcept;
    // 게임 코드를 불러도 되는 수신 Actor의 key인지다(사라진 Actor와 재생성 중인 Actor는 아니다).
    bool IsReceiving(const ReceiverKey& key) const noexcept;
    bool IsReceiving(ObjectHandle actor, const ExtensionReceiver& receiver) const noexcept;
    // receiverClass의 수신 Actor를 수신 순서로 모은다(사라진 Actor가 섞일 수 있다).
    Result<void> CollectReceivers(TypeId receiverClass, Array<ReceiverKey>& out) const noexcept;
    // RemoveReceiver 없이 사라진 Actor의 기록을 버린다.
    void PruneReceivers() noexcept;
    // 목록에서 이미 뺀 Actor의 컴포넌트를 떼고 끝을 알린다.
    void Leave(const ReceiverKey& key, const SharedPtr<ActorClassChain>& chain,
               Span<const CreatedComponent> created) noexcept;
    void CloseReceivers() noexcept;

    static uint32 RemapHandles(void* owner, ActorRegenerationRemap remap, void* user) noexcept;
    uint32 Remap(World& world, ActorRegenerationRemap remap, void* user) noexcept;
    void RefreshClassChains() noexcept;

    // --- 요청(ActorExtensionRequests.cpp) ---

    Result<void> CheckReceiverClass(TypeId receiverClass) const noexcept;
    const ComponentRequest* FindRequest(TypeId receiverClass, TypeId componentClass) const noexcept;
    ComponentRequest* FindRequest(TypeId receiverClass, TypeId componentClass) noexcept;
    // 항목이 비었으면 지운다.
    void DropEmptyClass(TypeId receiverClass) noexcept;
    // 그 클래스 단계의 요청을 등록 순서로 붙인다.
    void AttachRequests(const ReceiverKey& key, TypeId receiverClass) noexcept;
    void Attach(const ReceiverKey& key, TypeId receiverClass,
                const ComponentRequest& request) noexcept;
    void ReportFailure(const ReceiverKey& key, TypeId receiverClass,
                       const ComponentRequest& request, ErrorCode error) noexcept;
    // flags 때문에 만들지 않는지다.
    Result<bool> IsAlreadyCovered(ObjectHandle actor, const ComponentRequest& request) noexcept;
    Result<void> AttachToRoot(ObjectHandle actor, ObjectHandle component) noexcept;
    void ForgetCreated(ObjectHandle actor, ObjectHandle component) noexcept;
    // 재생성하는 사이에 요청이 사라졌거나 Actor가 더는 그 클래스의 파생이 아닌 컴포넌트를 지운다.
    void DropReleasedComponents(ObjectHandle actor) noexcept;
    void DestroyCreated(ObjectHandle actor, ObjectHandle component) noexcept;

    // --- event(ActorExtensionEvents.cpp) ---

    // run의 지금 단계 클래스의 처리기를 등록 순서로 부른다.
    Result<void> Deliver(EventRun& run, tags::TagId event) noexcept;
    // Deliver와 같고 실패를 로그로 남긴다(수신 시작과 끝은 알림 때문에 실패하지 않는다).
    void Announce(EventRun& run, tags::TagId event) noexcept;
    // 그 처리기가 key의 수신 시작을 아직 듣지 못했는지다(AddReceiver가 도는 중이다).
    bool IsYetToHearOf(const ReceiverKey& key, TypeId receiverClass, uint64 serial) const noexcept;
    // 처리기 하나를 부른다. 깊이를 넘었으면 부르지 않고 거짓이다.
    bool Invoke(ExtensionHandlerEntry& entry, ObjectHandle actor, tags::TagId event) noexcept;
    Result<void> AppendTypeName(StringBuilderBase& text, TypeId type) const noexcept;

    TypeRegistry& types_;
    Allocator& allocator_;
    World* world_ = nullptr;
    // World를 붙이거나 뗄 때마다 커진다.
    uint64 worldNumber_ = 0;
    HashMap<TypeId, ReceiverClass> classes_;
    HashMap<ObjectHandle, ExtensionReceiver> receivers_;
    HashMap<TypeId, SharedPtr<ActorClassGroup>> groups_;
    Array<LostReceiver> lost_;
    const EventRun* runs_ = nullptr;
    uint64 nextSerial_ = 1;
    // 수신 Actor가 이만큼 되면 사라진 것을 한 번 버린다.
    usize pruneAt_;
    uint32 depth_ = 0;
    // 깊이를 넘었다. 바깥 처리기까지 모두 돌아올 때까지 새 처리기를 부르지 않는다.
    bool tooDeep_ = false;
    bool leakReported_ = false;
    // unsettled인 수신 Actor나 lost_가 있다.
    bool unsettled_ = false;
};

} // namespace detail
} // namespace rocks
