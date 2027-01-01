#pragma once

#include "NetReplicationTestSupport.h"

namespace rocks::net::test {

// 다른 객체에 붙은 자리다. parent는 번호이고 0이면 붙지 않았다.
struct PlaceSpot {
    uint32 parent = 0;
    int32 value = 0;
    // parent에 더한 조각에 붙었으면 그 번호다. 루트나 부분 2에 붙었으면 0이다.
    uint32 piece = 0;

    friend bool operator==(const PlaceSpot&, const PlaceSpot&) noexcept = default;
};

// 붙을 수 있는 것이다. piece가 0이면 객체의 루트이고, label이 0이면 없다.
struct PlaceNode {
    uint32 label = 0;
    uint32 piece = 0;

    friend bool operator==(const PlaceNode&, const PlaceNode&) noexcept = default;
};

struct PlaceEvent {
    StringView name;
    uint32 label = 0;

    bool Is(StringView otherName, uint32 otherLabel) const noexcept {
        return name == otherName && label == otherLabel;
    }
};

// 서로 붙는 객체들을 World 없이 복제한다(Docs/Design/GameNetworking 6.31·6.32절). 부분 1이
// 배치이고(ReplicatedPlace::spot), 부분 2는 붙을 수 있는 곳이자 다른 객체를 강하게 가리킬 수 있는
// 것이다. 이쪽의 부모와 값은 locals_에 있고
// World처럼 고리를 허락하지 않는다.
//
// 적는 모양은 "finish:1 place:1 "이다. fail은 옮기지 못한 것, hold는 뗀 것, final은 끝낼 때의
// 자리로 바꾼 것이다.
//
// 조각은 실행 중에 더한 component다(6.35절). 부분 둘을 더한다: ReplicatedLinks와, 그 자리를 담는
// ReplicatedPlace다(target이 자기다). 조각의 번호는 객체와 따로 1부터이고 spare.count로 받는 쪽에
// 간다. 적는 이름도 다르다: start는 끝낸 것, move는 옮긴 것, stuck은 옮기지 못한 것, drop은 뗀 것,
// gone은 없앤 것이다.
class PlaceRig final : public PlacementAnswers {
public:
    using Hook = Delegate<void(const PlaceEvent&)>;
    using Refs = reflection_fixture::ReplicatedPlace;
    using Writer = reflection_fixture::ReplicatedWriter;
    using Links = reflection_fixture::ReplicatedLinks;
    using LinksChild = reflection_fixture::ReplicatedLinksChild;

    // 끝낼 때의 월드 자리는 값에 이것을 더한 것이다.
    static constexpr int32 FinalOffset = 1'000;
    static constexpr uint64 LimitMs = 5'000;

    explicit PlaceRig(ReplicationTypes& types, Allocator* objects = nullptr,
                      const NetServerReplicationDesc& desc = {}) noexcept;
    ~PlaceRig();

    // 만들고 등록한다. 번호는 1부터다.
    uint32 Add(uint32 parent = 0, int32 value = 0, const NetObjectOrigin& origin = {}) noexcept;
    // onLimb이면 부모의 부분 2에 붙인다.
    void Move(uint32 label, uint32 parent, int32 value, bool onLimb = false) noexcept;
    void MoveTo(uint32 label, const PlaceSpot& spot, bool onLimb = false) noexcept;
    // 배치와 무관한 값이다.
    void SetSpeed(uint32 label, int32 speed) noexcept;
    // 부분 2가 target의 루트를 강하게 가리킨다.
    void Link(uint32 label, uint32 target) noexcept;
    // 연결이 이 객체를 더 받지 못하게 한다. 받는 쪽에는 남는다.
    void Pause(uint32 label) noexcept;
    // 복제를 끝내고 객체는 남긴다. withFinal이면 끝낼 때의 자리도 보낸다.
    void Stop(uint32 label, bool withFinal = true) noexcept;
    void Destroy(uint32 label) noexcept;

    // owner에 조각을 더한다. ownType이면 schema 표에 없는 타입이다.
    uint32 AddPiece(uint32 owner, const PlaceSpot& spot, bool ownType = false) noexcept;
    void MovePiece(uint32 piece, const PlaceSpot& spot, bool onLimb = false) noexcept;
    // 자리를 갖지 않는 부분을 owner에 더한다. ReplicatedWriter다.
    void AddPlain(uint32 owner) noexcept;
    void RemovePiece(uint32 piece) noexcept;
    // 조각의 자리만 뺀다.
    void RemovePiecePlace(uint32 piece) noexcept;
    PlaceNode NodeOf(uint32 piece) const noexcept;

    void Write(TestPacket& packet) noexcept;
    ErrorCode Read(const TestPacket& packet) noexcept;
    void Lose(const TestPacket& packet) noexcept;
    ErrorCode Exchange() noexcept;
    // 서버가 다 보낼 때까지 주고받는다.
    void Settle() noexcept;
    // ms만큼 지난 뒤의 수신 단계다. 남은 수를 돌려준다.
    usize Apply(uint64 ms = 0) noexcept;
    // 그동안 멈춰 있었다. 시한은 많아야 250 ms를 센다.
    usize ApplyAfterStall(uint64 ms) noexcept;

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
    // 이쪽의 루트다. 놓은 뒤에도 준다.
    ObjectHandle RootOf(uint32 label) const noexcept {
        return copies_[label - 1].object;
    }

    // 이쪽 게임이 한 것처럼 한다. 고리가 되면 거짓이고 아무 일도 하지 않는다.
    bool AttachLocally(uint32 label, uint32 parent, int32 value) noexcept;
    bool AttachLocallyTo(uint32 label, const PlaceSpot& spot) noexcept;
    void KillLocally(uint32 label) noexcept;

    PlaceSpot LocalPiece(uint32 piece) const noexcept;
    PlaceSpot ServerPiece(uint32 piece) const noexcept;
    bool IsPieceStarted(uint32 piece) const noexcept;
    bool IsPieceLive(uint32 piece) const noexcept;
    bool IsPiecePlaced(uint32 piece) const noexcept;
    ObjectHandle PieceObject(uint32 piece) const noexcept;
    // 조각의 자리를 담은 부분의 번호다. 이쪽에 없으면 0이다.
    usize PlacePartOf(uint32 piece) noexcept;
    // 자리를 담은 부분의 필드다: 자기를 담은 것과 부모를 담은 것이다.
    Guid SelfField(uint32 piece) noexcept;
    Guid ParentField(uint32 piece) noexcept;
    bool AttachPieceLocally(uint32 piece, const PlaceSpot& spot) noexcept;
    void KillPiece(uint32 piece) noexcept;

    // 이쪽의 객체가 지금 받은 자리로 갈 수 있는지다.
    bool CanPlace(uint32 label) noexcept {
        return Ask(PlaceNode{.label = label}, ReceivedOf(label), 0).state ==
               NetPlacementState::Ready;
    }

    bool Traced(StringView expected) noexcept;
    uint32 Count(StringView entry) const noexcept;

    ServerSide server;
    ClientSide client;
    uint32 connection = 0;
    String trace;
    // Place가 메모리 없이 실패한다.
    bool placeFails = false;
    uint64 nowNs = 1;
    // PlacementOf와 PartPlacementOf가 불린 수다.
    uint32 asked = 0;
    uint32 askedParts = 0;
    // 적은 뒤에 부른다. 부분을 만든 때에는 적지 않고 "made"와 객체의 번호로 부른다. 만든 것은
    // client.host.lastMade다.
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

    struct ServedPiece {
        uint32 owner = 0;
        RootRef<Links> part;
        RootRef<Refs> place;
        PlaceSpot spot{};
    };

    struct PieceCopy {
        ObjectHandle object{};
        PlaceSpot spot{};
        bool started = false;
    };

    struct Received {
        bool attached = false;
        // 가리킨 부분이 있고 이쪽에서 잃지 않았다.
        bool needsPart = false;
        ObjectHandle part{};
        PlaceSpot spot{};
    };

    NetPlacementAnswer PlacementOf(NetObjectId id) noexcept override;
    bool Place(NetObjectId id) noexcept override;
    bool Hold(NetObjectId id) noexcept override;
    bool UseFinalPlace(NetObjectId id) noexcept override;
    NetPartsPlaced PlaceParts(NetObjectId id, const NetFieldMask& parts) noexcept override;
    bool HasPlace(ObjectHandle object) noexcept override;
    NetPlacementAnswer PartPlacementOf(NetObjectId id, ObjectHandle object) noexcept override;
    bool HoldParts(NetObjectId id, const NetFieldMask& parts) noexcept override;

    static void OnHost(void* user, HostCall call, NetObjectId id) noexcept;
    void Publish(uint32 label) noexcept;
    uint32 LabelOf(NetObjectId id) const noexcept;
    uint32 LabelOf(ObjectHandle object) const noexcept;
    // 이쪽의 조각이면 그 번호다. 부분 2거나 아직 값을 쓰지 못했으면 0이다.
    uint32 PieceOf(ObjectHandle object) noexcept;
    // 붙을 수 있는 부분이다: 부분 2이거나 끝낸 조각이다.
    bool IsJoinable(ObjectHandle object) noexcept;
    int32 NumberIn(ObjectHandle object) noexcept;
    // 이쪽 객체의 살아 있는 부분이다.
    bool IsLivePart(uint32 label, ObjectHandle object) const noexcept;
    // 이쪽 객체의 부분이면 그 번호다. 아니면 0이다.
    uint32 PartIndexOf(uint32 label, ObjectHandle object) const noexcept;
    Received ReceivedOf(uint32 label) noexcept;
    Received ReceivedOfPiece(uint32 piece, usize part) noexcept;
    Received ReceivedOf(PlaceNode node) noexcept;
    const PlaceSpot& SpotOf(PlaceNode node) const noexcept;
    PlaceNode Above(PlaceNode node) const noexcept;
    // node가 at이거나 그 위에 있다.
    bool IsAbove(PlaceNode node, PlaceNode at) const noexcept;
    // node를 받은 자리로 옮길 수 있는지다. part는 조각의 자리를 담은 부분이다.
    NetPlacementAnswer Ask(PlaceNode node, const Received& received, usize part) noexcept;
    // 더는 받지 않는 것이 사이에 있어 고리면 그것을 뗀다. 풀리지 않으면 거짓이다.
    bool OpenReleased(PlaceNode node, const PlaceSpot& spot) noexcept;
    void Orphan(uint32 parent) noexcept;
    void OrphanPiece(uint32 piece) noexcept;
    void Note(StringView name, uint32 label) noexcept;

    Array<Served> served_;
    Array<Copy> copies_;
    Array<ServedPiece> servedPieces_;
    Array<PieceCopy> pieceCopies_;
    Array<RootRef<Writer>> plains_;
};

} // namespace rocks::net::test
