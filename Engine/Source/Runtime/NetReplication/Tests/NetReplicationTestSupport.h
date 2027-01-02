#pragma once

#include "NetValueTestSupport.h"

#include <ReflectionTestFixtures/ReplicatedFixture.generated.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <NetReplication/NetClientReplication.h>
#include <NetReplication/NetReplicationStats.h>
#include <NetReplication/NetSchemaNames.h>
#include <NetReplication/NetServerReplication.h>
#include <NetTransport/NetFrameReader.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>

// 권한 쪽과 받는 쪽을 World와 세션 없이 잇는 시험 도구다(Docs/Design/GameNetworking 6.17절).
// 구현은 NetReplicationTestSupport.cpp에 있다.
namespace rocks::net::test {

// 살아 있는 동안 남은 NetRepl 로그의 수를 센다. text를 주면 글도 한 줄씩 모은다.
class LogCounter final : public RuntimeLogSink {
public:
    explicit LogCounter(Allocator& allocator, String* text = nullptr) noexcept;

    Result<void> Write(const LogEvent& event) noexcept override;

    Result<void> Flush() noexcept override {
        return Result<void>::Success();
    }

    uint32 warnings = 0;
    uint32 errors = 0;

private:
    String* text_;
    LogSystem logs_;
    LogInstallScope installed_{logs_};
};

struct ReplicationTypes {
    ReplicationTypes() noexcept;

    SystemAllocator allocator;
    // 양쪽이 함께 쓴다. 그래서 두 상태의 이름을 byte로 견줄 수 있다.
    NamePool names;
    TypeRegistry types;
    ModuleRegistration bindings;
    TypeRegistrationToken childToken{};      // ReplicatedWriterChild
    TypeRegistrationToken modelChildToken{}; // ReplicatedModelChild
    // 등록했지만 표에는 없다. 복제 필드를 더하지 않은 ReplicatedLinksChild다.
    TypeRegistrationToken linksChildToken{};
    TypeRegistrationToken rpcChildToken{}; // RpcModelChild
    NetSchemaCache schemas;
    NetSchemaTable table;
};

// 시험이 끼어들 수 있는 host의 함수다.
enum class HostCall : uint8 {
    Spawn,
    Finish,
    Destroy,
    SpawnSubobject,
    FinishSubobject,
    DestroySubobject,
    Detach,
    Bind,
    Unbind,
    SetRole,
    RoleChanged,
};

// 배치를 받는 시험이 host의 배치 함수를 대신 답한다.
class PlacementAnswers {
public:
    virtual NetPlacementAnswer PlacementOf(NetObjectId id) noexcept = 0;
    virtual bool Place(NetObjectId id) noexcept = 0;
    virtual bool Hold(NetObjectId id) noexcept = 0;
    virtual bool UseFinalPlace(NetObjectId id) noexcept = 0;

    // 배치 부분을 쓰는 시험만 답한다.
    virtual NetPartsPlaced PlaceParts(NetObjectId, const NetFieldMask& parts) noexcept {
        CHECK(false);
        return NetPartsPlaced{.done = parts};
    }

    virtual bool HasPlace(ObjectHandle) noexcept {
        CHECK(false);
        return false;
    }

    virtual NetPlacementAnswer PartPlacementOf(NetObjectId, ObjectHandle) noexcept {
        CHECK(false);
        return NetPlacementAnswer{};
    }

    virtual bool HoldParts(NetObjectId, const NetFieldMask&) noexcept {
        CHECK(false);
        return false;
    }

protected:
    ~PlacementAnswers() = default;
};

// Registry만으로 객체를 만든다. 기본 subobject는 firstPart와 otherParts다.
class RegistryHost final : public NetObjectHost {
public:
    RegistryHost(ObjectRegistry& registry, Allocator& allocator) noexcept;

    Result<void> Spawn(const NetSpawnRequest& request, Span<ObjectHandle> parts) noexcept override;
    Result<NetFinishResult> FinishSpawn(NetObjectId id, ObjectHandle root) noexcept override;
    void OnGivenUp(NetObjectId id, TypeId type, bool owned, ErrorCode error) noexcept override {
        ++givenUp;
        lastGivenUp = {id, type, owned, error};
    }

    void Destroy(NetObjectId id, ObjectHandle root, NetDestroyReason reason) noexcept override;
    Result<ObjectHandle> SpawnSubobject(NetObjectId id, ObjectHandle root,
                                        TypeId type) noexcept override;
    Result<void> FinishSubobject(NetObjectId id, ObjectHandle root,
                                 ObjectHandle object) noexcept override;
    void DestroySubobject(NetObjectId id, ObjectHandle root, ObjectHandle object) noexcept override;
    void Detach(NetObjectId id, ObjectHandle root, bool keepsParts) noexcept override;
    void DropKeptParts(ObjectHandle root) noexcept override;
    bool HasStarted() const noexcept override {
        return started;
    }
    ObjectHandle FindPlaced(const NetPlacedObject& placed) const noexcept override;
    Result<void> Bind(NetObjectId id, const NetPlacedObject& placed, uint64 partsHash,
                      Span<ObjectHandle> parts) noexcept override;
    void Unbind(NetObjectId id, ObjectHandle root) noexcept override;
    void SetRole(NetObjectId id, ObjectHandle root, NetRole role, bool owned) noexcept override;
    void OnRoleChanged(NetObjectId id, ObjectHandle root, NetRole role,
                       bool owned) noexcept override;
    NetObjectPhase PhaseOf(ObjectHandle root, ObjectHandle part) const noexcept override;
    bool WaitsToStart(ObjectHandle, ObjectHandle) const noexcept override {
        return playing ? startSuspended : waitsToStart;
    }

    NetPlacementAnswer PlacementOf(NetObjectId id, ObjectHandle root) const noexcept override;
    bool Place(NetObjectId id, ObjectHandle root) noexcept override;
    bool Hold(NetObjectId id, ObjectHandle root) noexcept override;
    bool UseFinalPlace(NetObjectId id, ObjectHandle root) noexcept override;
    NetPartsPlaced PlaceParts(NetObjectId id, ObjectHandle root,
                              const NetFieldMask& parts) noexcept override;
    bool HasPlace(ObjectHandle object) const noexcept override;
    NetPlacementAnswer PartPlacementOf(NetObjectId id, ObjectHandle root,
                                       ObjectHandle object) const noexcept override;
    bool HoldParts(NetObjectId id, ObjectHandle root, const NetFieldMask& parts) noexcept override;
    bool TakeSavedReference(ObjectHandle object, const Guid& field) noexcept override {
        const bool taken = object == savedObject && field == savedField;
        savedObject = taken ? ObjectHandle{} : savedObject;
        return taken;
    }

    // 레벨에 놓인 객체를 만든다. 루트를 돌려준다.
    ObjectHandle MakePlaced(const NetPlacedObject& placed, Span<const TypeId> parts) noexcept;

    // 레벨을 내린다. 그 레벨의 객체가 모두 없어진다.
    void DropLevel(uint32 level) noexcept;

    // 번호에 이은 객체인지다.
    bool IsBound(ObjectHandle root) const noexcept;

    // 이 루트에 대해 들은 것이 이것과 같은지다. parts는 루트까지 센 객체 수다.
    bool Knows(ObjectHandle root, NetRole role, bool owned, usize parts) const noexcept;

    // 떼어 낸 뒤 남겨 둔 객체나 그 부분인지다.
    bool IsDetached(ObjectHandle object) const noexcept;

    // 게임이 스스로 없앤 것처럼 한다. 객체를 빌린 동안이면 다음 회수까지 남는다.
    void Lose(ObjectHandle root) noexcept;
    void LosePart(ObjectHandle root, ObjectHandle part) noexcept;
    // 레벨에 놓인 객체가 base번째 기본 부분을 스스로 없앤다. 없으면 거짓이다.
    bool LoseBasePart(ObjectHandle root, usize base) noexcept;

    ObjectRegistry& registry;
    ObjectAccessContext access;
    // null이면 배치 함수가 오지 않아야 한다.
    PlacementAnswers* placement = nullptr;
    // 부분 1의 타입이다.
    TypeId firstPart;
    // 부분 2부터의 타입이다.
    TypeId otherParts;
    // Spawn의 답이다. None이 아니면 이 오류로 실패한다.
    ErrorCode spawnError = ErrorCode::None;
    // 이 prefab의 Spawn은 NotReady로 실패한다.
    Guid loadingPrefab{};
    // 마지막 Spawn이 받은 출처다. 출처가 없었으면 null이다.
    UniquePtr<NetKeptOrigin> lastOrigin;
    uint32 spawnCalls = 0;
    // OnGivenUp이 받은 것이다.
    struct GivenUp {
        NetObjectId id;
        TypeId type{};
        bool owned = false;
        ErrorCode error = ErrorCode::None;
    };
    GivenUp lastGivenUp;
    uint32 givenUp = 0;
    ErrorCode subobjectError = ErrorCode::None;
    // TakeSavedReference가 한 번 참이라고 할 자리다.
    ObjectHandle savedObject;
    Guid savedField{};
    // Bind의 답이다.
    ErrorCode bindError = ErrorCode::None;
    // 이 타입의 SpawnSubobject는 NotFound로 실패한다.
    TypeId refusedType{};
    // null이 아니면 SpawnSubobject가 이 타입을 대신 만든다.
    TypeId wrongType{};
    // 이 타입의 FinishSubobject는 InvalidArgument로 실패한다.
    TypeId unstartableType{};
    // FinishSpawn과 FinishSubobject의 답이다. onCall 뒤에 읽으므로 그 안에서 정해도 된다.
    ErrorCode finishError = ErrorCode::None;
    ErrorCode finishSubobjectError = ErrorCode::None;
    NetFieldMask lost{};
    // 거짓이면 모든 객체가 아직 시작 전이다.
    bool playing = true;
    // 시작 전인 것이 곧 시작할 것인지다.
    bool startSuspended = false; // 시작했지만 시작 함수가 끝나지 않았다
    bool waitsToStart = true;
    uint32 spawned = 0;
    uint32 finished = 0;
    uint32 destroyed = 0;
    NetDestroyReason lastReason = NetDestroyReason::Reset;
    bool lastOwned = false;
    NetRole lastRole = NetRole::None;
    uint32 rolesStored = 0;
    uint32 roleChanges = 0;
    uint32 subobjectsMade = 0;
    uint32 subobjectsFinished = 0;
    uint32 subobjectsDestroyed = 0;
    uint32 detached = 0;
    uint32 detachedWithCalls = 0; // keepsParts인 것
    uint32 keptPartsDropped = 0;  // DropKeptParts의 수다
    bool started = true;          // HasStarted의 답이다
    uint32 bound = 0;
    uint32 unbound = 0;
    uint64 lastPartsHash = 0;
    // Bind가 받은 순서대로 NetPlacedObject::asSaved다. 첫째가 bit 0이다.
    uint64 boundAsSaved = 0;
    ObjectHandle lastDetached{};
    ObjectHandle lastMade{};     // 마지막에 만든 루트나 subobject다
    ObjectHandle lastFinished{}; // 마지막에 끝낸 것이다
    ObjectHandle lastDropped{};  // DestroySubobject가 마지막에 없앤 것이다
    // 그 함수의 끝에 부른다. Destroy면 까닭은 lastReason이다.
    void (*onCall)(void* user, HostCall call, NetObjectId id) noexcept = nullptr;
    void* onCallUser = nullptr;

private:
    struct Made {
        explicit Made(Allocator& allocator) noexcept : parts(allocator), base(allocator) {
        }

        ObjectHandle root{};
        Array<RootRef<Object>> parts;
        // 레벨에 놓인 것이면 level이 0이 아니고, base는 그때의 부분이다.
        NetPlacedObject placed{};
        Array<ObjectHandle> base;
        // 이은 번호다.
        NetObjectId id{};
        NetRole role = NetRole::None;
        bool owned = false;
        bool finished = false;
        bool detached = false;
    };

    const Made* FindMade(ObjectHandle root) const noexcept;
    Made* FindMade(ObjectHandle root) noexcept;
    void Tell(HostCall call, NetObjectId id) noexcept;
    void CollectNow() noexcept;

    Allocator& allocator_;
    Array<Made> made_;
};

struct ServerSide {
    explicit ServerSide(ReplicationTypes& types,
                        const NetServerReplicationDesc& desc = {}) noexcept;

    template <class T>
    RootRef<T> Make() noexcept {
        auto created = registry.NewObject<T>(access, TypeIdOf<T>(), {}, {});
        CHECK(created);
        return created ? Move(created.Value()) : RootRef<T>();
    }

    // 시험은 한 스레드이고 root가 객체를 붙들므로 빌린 뒤에도 주소를 쓴다.
    template <class T>
    T& Get(const RootRef<T>& root) noexcept {
        auto borrow = registry.Resolve<T>(access, root.Handle());
        CHECK(borrow);
        return *borrow.Value().Get().Value();
    }

    // mayFail이면 메모리가 없어 실패해도 된다. 다음 패스가 이어서 한다.
    void Pass(bool mayFail = false) noexcept;
    // BeginPass를 스스로 부른 시험이 뒤에 부른다.
    void Judge() noexcept;
    // setter가 없는 필드를 쓴 뒤에 부른다.
    void Mark(ObjectHandle object, StringView field) noexcept;
    Guid FieldId(ObjectHandle object, StringView field) noexcept;

    PlainReferences references;
    NetStatBlock stats;
    NetValueContext context{};
    ObjectRegistry registry;
    ObjectAccessContext access;
    NetServerReplication replication;
    uint32 tick = 0;
    // 있으면 판정을 이것의 작업으로 나눈다. 어느 방식이든 결과가 같아야 한다.
    NetJobRunner* judges = nullptr;
    // 패스 사이의 시간이다. 100이면 모든 패스가 전체 판정을 한다.
    double tickMs = 100.0;
    double nowMs = 0.0;
    NetWatchedClock watched; // 한 tick이 250 ms보다 길면 멈춘 것이다
    // 쓴 패킷마다 캡처의 쪽지가 본문과 맞는지 본다. 거짓이면 쪽지 없이 쓴다.
    bool takesNotes = true;
    SharedPtr<const NetCaptureNames> captureNames;
    NetSchemaNames schemaNames;
};

struct ClientSide {
    // names가 null이면 types의 이름 표를 쓴다.
    explicit ClientSide(ReplicationTypes& types, const NetClientReplicationDesc& desc = {},
                        Allocator* objects = nullptr, NamePool* names = nullptr) noexcept;

    // 이 번호의 부분이다. 없으면 null이다.
    template <class T>
    T* Get(NetObjectId id, usize part = 0) noexcept {
        const NetStateRef ref = replication.StateOf(id, part);
        if (!ref.IsValid() || replication.Store().Object(ref).IsNull()) {
            return nullptr;
        }

        auto borrow = registry.Resolve<T>(host.access, replication.Store().Object(ref));
        return borrow ? borrow.Value().Get().Value() : nullptr;
    }

    PlainReferences references;
    NetStatBlock stats;
    NetValueContext context{};
    ObjectRegistry registry;
    RegistryHost host;
    NetClientReplication replication;
};

inline constexpr usize TestPacketBytes = 320;
// 실제 연결은 거의 모든 패킷 앞에 Ack를 싣는다. 시험 패킷도 다른 frame(Ping)으로 시작한다.
inline constexpr usize TestLeadingBytes = 9;
inline constexpr usize TestLedgerItems = 4096;

struct TestPacket {
    uint8 body[1200]{};
    usize bytes = 0;
    NetPacketItem items[NetMaxPacketItems]{};
    usize itemCount = 0;
    uint64 number = 0;
    bool more = false;
    // State나 Rpc frame의 쪽지다(NetStateNotes.h). 없으면 비어 있다.
    uint8 notes[4096]{};
    usize noteBytes = 0;
    bool isNoteCut = false; // 쪽지를 만들 메모리가 없었다

    Span<const uint8> Notes() const noexcept {
        return Span<const uint8>(notes, noteBytes);
    }

    Span<const uint8> Body() const noexcept {
        return Span<const uint8>(body, bytes);
    }
};

// 큰 레코드가 가는, 순서가 있고 잃지 않는 길이다. 상대가 처리하는 때는 시험이 정한다.
class TestMessages final : public NetMessageSender {
public:
    explicit TestMessages(Allocator& allocator) noexcept
        : queue_(allocator), allocator_(allocator) {
    }

    Result<uint32> TrySendMessage(Span<const uint8> message,
                                  const NetMessageOptions&) noexcept override;

    NetMessageRoom MessageRoom() const noexcept override {
        ++asked;
        return room;
    }

    // 가장 앞의 메시지를 상대가 읽고 서버가 그 확인을 받는다. 없으면 거짓이다. 읽지 못하면
    // 메시지는 남고 error에 오류가 있다.
    bool DeliverNext(ServerSide& server, ClientSide& client, uint32 connection) noexcept;

    // 가장 앞의 메시지다. 없으면 비어 있다.
    Span<const uint8> Front() const noexcept {
        return queue_.IsEmpty() ? Span<const uint8>() : queue_[0].bytes.View();
    }

    Span<const uint8> FrontNotes() const noexcept {
        return queue_[0].notes.View();
    }

    bool IsFrontNoteCut() const noexcept {
        return queue_[0].isNoteCut;
    }

    bool WantsNotes() const noexcept override {
        return schemas != nullptr;
    }

    usize Count() const noexcept {
        return queue_.Size();
    }

    uint32 FrontSequence() const noexcept {
        return queue_[0].sequence;
    }

    void Pop() noexcept {
        CHECK(queue_.TryRemoveAt(0));
    }

    // None이 아니면 보내기가 이 오류로 실패한다.
    ErrorCode failure = ErrorCode::None;
    ErrorCode error = ErrorCode::None;
    // MessageRoom의 답이다.
    NetMessageRoom room{.now = NetMaxReliableMessageBytes, .largest = NetMaxReliableMessageBytes};
    // 보내려 한 횟수와 자리를 물은 횟수다.
    uint32 attempts = 0;
    mutable uint32 asked = 0;
    // 있으면 캡처의 쪽지를 받고, 보낼 때마다 메시지와 맞는지 본다.
    const ServerSide* schemas = nullptr;

private:
    struct Message {
        explicit Message(Allocator& allocator) noexcept : bytes(allocator), notes(allocator) {
        }

        uint32 sequence = 0;
        Array<uint8> bytes;
        Array<uint8> notes; // 첫 조각에 붙을 쪽지다
        bool isNoteCut = false;
    };

    Array<Message> queue_;
    Allocator& allocator_;
    uint32 next_ = 7;
};

// 패킷 하나를 만든다. 보낼 것이 없으면 bytes가 0이다.
void WritePacket(ServerSide& server, uint32 connection, TestPacket& packet,
                 usize capacity = TestPacketBytes, usize ledgerItems = TestLedgerItems) noexcept;
// 예측하는 객체만 담은 패킷이다. WriteControlledAs의 답을 돌려준다.
bool WriteControlled(ServerSide& server, uint32 connection, TestPacket& packet,
                     usize capacity = TestPacketBytes, usize reservedBytes = 0) noexcept;
// NetJobRunner의 작업 안에서 부르는 것이다. TryReserveWriters를 먼저, FinishWrites를 뒤에 부른다.
void WritePacketAs(ServerSide& server, uint32 worker, uint32 connection, TestPacket& packet,
                   usize capacity = TestPacketBytes) noexcept;

// 받는 쪽에 넣는다. 오류가 없으면 None이다.
ErrorCode ReadPacket(ClientSide& client, Span<const uint8> body) noexcept;

void Resolve(ServerSide& server, uint32 connection, const TestPacket& packet,
             bool delivered) noexcept;

// 한 패스에 보낼 것을 모두 보내고 모두 도착시킨다. 패킷에 들어가지 않는 것은 메시지로 간다. 보낸
// 패킷 수를 돌려준다.
uint32 Deliver(ServerSide& server, ClientSide& client, uint32 connection,
               usize capacity = TestPacketBytes) noexcept;

// 객체 하나를 등록하며 정한 것이다.
struct TestScope {
    bool ownerOnly = false;
    bool keep = false; // keepWhenOutOfScope
    NetGroupId group{};
    NetGroupId allies{}; // SetFieldGroup("Allies")
    StringView closed{}; // SetFieldReplicated로 끈 루트의 필드
};

// 받는 쪽의 객체 집합, 구성, 역할, 보이는 상태가 권한 쪽의 그 연결 몫과 같은지다. scopes는
// objects와 나란하고, 비었으면 모두 처음 값이다.
bool HasConverged(ServerSide& server, ClientSide& client, uint32 connection,
                  Span<const NetObjectId> objects, Span<const TestScope> scopes = {}) noexcept;

// net.dump_state가 쓰는 두 글이 같은 상태를 말하는지다. 이 연결이 확인한 모든 줄이 받는 쪽에 같은
// 차례로 있어야 한다. 받는 쪽에는 멈춘 객체와 더 보내지 않는 필드의 줄이 더 있을 수 있다. 다르면
// 받는 쪽에 없는 첫 줄을 로그로 남긴다.
bool IsDumpReceived(ServerSide& server, const ClientSide& client, uint32 connection) noexcept;

} // namespace rocks::net::test
