#pragma once

#include "NetReplicationTestSupport.h"

// 받는 쪽이 host와 게임 코드를 부른 순서를 글자로 적어 견주는 시험
// 도구다(Docs/Design/GameNetworking 6.19절). 구현은 NetApplyTestSupport.cpp에 있다.
namespace rocks::net::test {

// 할당을 정한 번째부터 error로 실패시킨다. 시험 도구가 스스로 할당하는 동안은 세지 않는다.
class ShortAllocator final : public Allocator {
public:
    explicit ShortAllocator(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    // 지금부터 센 first번째다. lasting이면 그 뒤도 모두 실패한다.
    void Fail(uint32 first, bool lasting) noexcept {
        attempts_ = 0;
        first_ = first;
        lasting_ = lasting;
    }

    void Stop() noexcept {
        first_ = 0;
    }

    uint32 Attempts() const noexcept {
        return attempts_;
    }

    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag = 0) noexcept override {
        if (first_ != 0 && paused == 0) {
            ++attempts_;
            if (attempts_ == first_ || (lasting_ && attempts_ > first_)) {
                return Result<void*>::Failure(error);
            }
        }

        return allocator_.Allocate(bytes, alignment, tag);
    }

    Result<void> Deallocate(void* address) noexcept override {
        return allocator_.Deallocate(address);
    }

    uint32 paused = 0;
    ErrorCode error = ErrorCode::OutOfMemory;

private:
    Allocator& allocator_;
    uint32 attempts_ = 0;
    uint32 first_ = 0;
    bool lasting_ = false;
};

// 부른 것 하나다. label은 객체의 번호(NetObjectId::Index)이고, 실행 중에 더한
// subobject는 번호에 partLabels를 곱하고 만든 순서를 더한 것이다.
struct ApplyEvent {
    StringView name; // "spawn", "Apply.power", "Heard.power", "On.power"
    uint32 label = 0;
    // 필드 통지에만 있다.
    reflection_fixture::ReplicatedListener* self = nullptr;
    const reflection_fixture::ReplicatedCall* call = nullptr;

    bool Is(StringView otherName, uint32 otherLabel) const noexcept {
        return name == otherName && label == otherLabel;
    }
};

// 서버와 클라이언트 하나에 ReplicatedListener만 둔다. 클라이언트의 모든 객체를 구독한다.
//
// 적는 모양은 "spawn:1 finish:1 *On.power:1 "이다. 필드 통지의 앞 글자는 문맥이다: *는 첫 값, ~는
// 받은 값의 통지가 아닌 것(이쪽 setter), 없으면 있던 객체의 갱신이다. 끝의 ^는 아직 시작하기
// 전이라는 뜻이다.
class ApplyRig {
public:
    using Listener = reflection_fixture::ReplicatedListener;
    using Hook = Delegate<void(const ApplyEvent&)>;

    explicit ApplyRig(ReplicationTypes& types, Allocator* objects = nullptr,
                      const NetServerReplicationDesc& desc = {},
                      const NetClientReplicationDesc& clientDesc = {}) noexcept;
    ~ApplyRig();

    // 만들고 등록한다. 번호는 1부터다.
    NetObjectId Add(uint32 baseSubobjects = 0) noexcept;
    // 실행 중에 붙인다.
    Listener& AddPart(NetObjectId id) noexcept;

    Listener& Server(NetObjectId id) noexcept;
    ObjectHandle ServerHandle(NetObjectId id) const noexcept;
    // 모르는 객체면 0이다.
    uint32 LabelOf(ObjectHandle object) const noexcept;
    // 없앴으면 null이다.
    Listener* Client(uint32 label) noexcept;
    Listener* FindClient(ObjectHandle object) noexcept;
    ObjectHandle ClientHandle(uint32 label) const noexcept;

    void SetItems(NetObjectId id, Span<const int32> values) noexcept;
    void SetPair(NetObjectId id, usize member, ObjectHandle target) noexcept;
    void AddLink(NetObjectId id, int32 key, ObjectHandle target) noexcept;
    void SetSparks(NetObjectId id, Span<const int32> heats) noexcept;

    // 한 패스를 frame 하나에 담는다.
    void Write(TestPacket& packet) noexcept;
    // 담아 온 것을 넣는다. 읽지 못했으면 잃은 것으로 한다.
    ErrorCode Read(const TestPacket& packet) noexcept;
    ErrorCode Exchange() noexcept;
    // 서버가 다 보낼 때까지 주고받는다.
    void Settle() noexcept;

    // 적은 것이 expected와 같은지 보고 비운다. 다르면 둘을 로그로 남긴다.
    bool Traced(StringView expected) noexcept;
    // 이 이름과 번호가 적힌 수다.
    uint32 Count(StringView entry) const noexcept;

    ReplicationTypes& types;
    ServerSide server;
    ClientSide client;
    uint32 connection = 0;
    String trace;
    // 객체 하나에 더하는 subobject보다 커야 번호가 겹치지 않는다.
    uint32 partLabels = 10;
    // null이 아니면 시험 도구가 할당하는 동안 멈춘다.
    ShortAllocator* shortage = nullptr;
    // 적은 뒤에 부른다. 여기서 게임 코드처럼 객체를 고치고 없앤다.
    Hook onEvent;

private:
    struct Known {
        uint32 label = 0;
        ObjectHandle object{};
    };

    struct Served {
        NetObjectId id{};
        RootRef<Listener> root;
        RootRef<reflection_fixture::ReplicatedWriter> base[2];
    };

    void Listen(Listener& listener, ObjectHandle object) noexcept;
    void OnHost(HostCall call, NetObjectId id) noexcept;
    void Note(const ApplyEvent& event, bool field) noexcept;
    StringView FieldName(Guid field) const noexcept;

    Array<Known> known_;
    Array<Served> served_;
    Array<RootRef<Listener>> parts_;
    TypeLease type_;
};

} // namespace rocks::net::test
