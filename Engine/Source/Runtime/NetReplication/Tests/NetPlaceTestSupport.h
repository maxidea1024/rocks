#pragma once

#include "NetReplicationTestSupport.h"

namespace rocks::net::test {

// 다른 객체에 붙은 자리다. parent는 번호이고 0이면 붙지 않았다.
struct PlaceSpot {
    uint32 parent = 0;
    int32 value = 0;

    friend bool operator==(const PlaceSpot&, const PlaceSpot&) noexcept = default;
};

struct PlaceEvent {
    StringView name;
    uint32 label = 0;

    bool Is(StringView otherName, uint32 otherLabel) const noexcept {
        return name == otherName && label == otherLabel;
    }
};

// 서로 붙는 객체들을 World 없이 복제한다(Docs/Design/GameNetworking 6.31·6.32절). 부분 1이
// 배치이고(ReplicatedReferences: target이 부모, members[0]이 부모의 부분, count가 값), 부분 2는
// 붙을 수 있는 곳이자 다른 객체를 강하게 가리킬 수 있는 것이다. 이쪽의 부모와 값은 locals_에 있고
// World처럼 고리를 허락하지 않는다.
//
// 적는 모양은 "finish:1 place:1 "이다. fail은 옮기지 못한 것, hold는 뗀 것, final은 끝낼 때의
// 자리로 바꾼 것이다.
class PlaceRig final : public PlacementAnswers {
public:
    using Hook = Delegate<void(const PlaceEvent&)>;
    using Refs = reflection_fixture::ReplicatedReferences;
    using Writer = reflection_fixture::ReplicatedWriter;
    using Links = reflection_fixture::ReplicatedLinks;

    // 끝낼 때의 월드 자리는 값에 이것을 더한 것이다.
    static constexpr int32 FinalOffset = 1'000;
    static constexpr uint64 LimitMs = 5'000;

    explicit PlaceRig(ReplicationTypes& types, Allocator* objects = nullptr,
                      const NetServerReplicationDesc& desc = {}) noexcept;
    ~PlaceRig();

    // 만들고 등록한다. 번호는 1부터다.
    uint32 Add(uint32 parent = 0, int32 value = 0) noexcept;
    // onLimb이면 부모의 부분 2에 붙인다.
    void Move(uint32 label, uint32 parent, int32 value, bool onLimb = false) noexcept;
    // 배치와 무관한 값이다.
    void SetSpeed(uint32 label, int32 speed) noexcept;
    // 부분 2가 target의 루트를 강하게 가리킨다.
    void Link(uint32 label, uint32 target) noexcept;
    // 연결이 이 객체를 더 받지 못하게 한다. 받는 쪽에는 남는다.
    void Pause(uint32 label) noexcept;
    // 복제를 끝내고 객체는 남긴다. withFinal이면 끝낼 때의 자리도 보낸다.
    void Stop(uint32 label, bool withFinal = true) noexcept;
    void Destroy(uint32 label) noexcept;

    void Write(TestPacket& packet) noexcept;
    ErrorCode Read(const TestPacket& packet) noexcept;
    void Lose(const TestPacket& packet) noexcept;
    ErrorCode Exchange() noexcept;
    // 서버가 다 보낼 때까지 주고받는다.
    void Settle() noexcept;
    // ms만큼 지난 뒤의 수신 단계다. 남은 수를 돌려준다.
    usize Apply(uint64 ms = 0) noexcept;

    NetObjectId IdOf(uint32 label) const noexcept;
    // 이쪽의 자리다.
    PlaceSpot Local(uint32 label) const noexcept;
    PlaceSpot Server(uint32 label) const noexcept;
    bool IsFinished(uint32 label) const noexcept;
    bool IsReleased(uint32 label) const noexcept;
    bool IsLive(uint32 label) const noexcept;
    // 끝났고 이쪽의 자리가 서버와 같다.
    bool IsPlaced(uint32 label) const noexcept;
    // 이쪽의 부분이다. 복제 중이어야 한다.
    ObjectHandle PartOf(uint32 label, usize part) const noexcept;
    // 이쪽 게임이 한 것처럼 한다. 고리가 되면 거짓이고 아무 일도 하지 않는다.
    bool AttachLocally(uint32 label, uint32 parent, int32 value) noexcept;
    void KillLocally(uint32 label) noexcept;

    bool Traced(StringView expected) noexcept;
    uint32 Count(StringView entry) const noexcept;

    ServerSide server;
    ClientSide client;
    uint32 connection = 0;
    String trace;
    // Place가 메모리 없이 실패한다.
    bool placeFails = false;
    uint64 nowNs = 1;
    // PlacementOf가 불린 수다.
    uint32 asked = 0;
    // 적은 뒤에 부른다.
    Hook onEvent;

private:
    struct Served {
        NetObjectId id{};
        RootRef<Writer> root;
        RootRef<Refs> place;
        RootRef<Links> limb;
        PlaceSpot spot{};
        bool onLimb = false;
        bool withFinal = false;
    };

    struct Copy {
        ObjectHandle object{};
        PlaceSpot spot{};
        bool finished = false;
        bool released = false;
        bool final = false;
    };

    struct Received {
        bool attached = false;
        bool needsLimb = false;
        bool hasLimb = false;
        PlaceSpot spot{};
    };

    NetPlacementAnswer PlacementOf(NetObjectId id) noexcept override;
    bool Place(NetObjectId id) noexcept override;
    bool Hold(NetObjectId id) noexcept override;
    bool UseFinalPlace(NetObjectId id) noexcept override;

    static void OnHost(void* user, HostCall call, NetObjectId id) noexcept;
    void Publish(uint32 label) noexcept;
    uint32 LabelOf(NetObjectId id) const noexcept;
    uint32 LabelOf(ObjectHandle object) const noexcept;
    Received ReceivedOf(uint32 label) noexcept;
    // label이 at이거나 그 위에 있다.
    bool IsAbove(uint32 label, uint32 at) const noexcept;
    void Orphan(uint32 parent) noexcept;
    void Note(StringView name, uint32 label) noexcept;

    Array<Served> served_;
    Array<Copy> copies_;
};

} // namespace rocks::net::test
