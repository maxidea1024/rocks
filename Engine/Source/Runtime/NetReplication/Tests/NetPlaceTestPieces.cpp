#include "NetPlaceTestSupport.h"

// PlaceRig의 조각이다.
namespace rocks::net::test {

using namespace reflection_fixture;

namespace {

constexpr int32 LimbPiece = -1; // NetPlaceTestSupport.cpp의 LimbNumber다
constexpr int32 PieceAttached = 1;
constexpr int32 PieceValueScale = 2;
// 부분 0은 루트, 1은 자리, 2는 limb다.
constexpr usize FirstAddedPart = 3;

} // namespace

uint32 PlaceRig::AddPiece(uint32 owner, const PlaceSpot& spot, bool ownType) noexcept {
    ServedPiece served;
    served.owner = owner;
    auto part = server.registry.NewObject<Links>(
        server.access, ownType ? TypeIdOf<LinksChild>() : TypeIdOf<Links>(), {}, {});
    CHECK(part);
    served.part = rocks::Move(part.Value());
    served.place = server.Make<Refs>();
    const ObjectHandle added = served.part.Handle();
    const ObjectHandle place = served.place.Handle();
    CHECK(servedPieces_.TryPushBack(rocks::Move(served)));
    CHECK(pieceCopies_.TryPushBack(PieceCopy{}));
    const auto piece = static_cast<uint32>(servedPieces_.Size());
    server.Get(servedPieces_[piece - 1].part).spare.count = static_cast<int32>(piece);
    server.Mark(added, "spare");
    MovePiece(piece, spot);
    CHECK(server.replication.AddSubobject(IdOf(owner), added, server.context,
                                          ownType ? TypeIdOf<Links>() : TypeId{}));
    CHECK(server.replication.AddSubobject(IdOf(owner), place, server.context));
    return piece;
}

void PlaceRig::AddPlain(uint32 owner) noexcept {
    auto part = server.Make<Writer>();
    CHECK(server.replication.AddSubobject(IdOf(owner), part.Handle(), server.context));
    CHECK(plains_.TryPushBack(rocks::Move(part)));
}

void PlaceRig::MovePiece(uint32 piece, const PlaceSpot& spot, bool onLimb) noexcept {
    ServedPiece& served = servedPieces_[piece - 1];
    served.spot = spot;
    Refs& refs = server.Get(served.place);
    refs.target = WeakObjectRef<Object>(served.part.Handle());
    refs.spot.parents.Clear();
    if (spot.parent != 0) {
        const Served& parent = served_[spot.parent - 1];
        CHECK(refs.spot.parents.TryPushBack(WeakObjectRef<Object>(parent.root.Handle())));
        if (onLimb) {
            CHECK(refs.spot.parents.TryPushBack(WeakObjectRef<Object>(parent.limb.Handle())));
        } else if (spot.piece != 0) {
            CHECK(refs.spot.parents.TryPushBack(
                WeakObjectRef<Object>(servedPieces_[spot.piece - 1].part.Handle())));
        }
    }

    refs.spot.count = spot.value * PieceValueScale + (spot.parent != 0 ? PieceAttached : 0);
    server.Mark(served.place.Handle(), "target");
    server.Mark(served.place.Handle(), "spot");
}

void PlaceRig::RemovePiece(uint32 piece) noexcept {
    CHECK(server.replication.RemoveSubobject(servedPieces_[piece - 1].part.Handle()));
    RemovePiecePlace(piece);
}

void PlaceRig::RemovePiecePlace(uint32 piece) noexcept {
    CHECK(server.replication.RemoveSubobject(servedPieces_[piece - 1].place.Handle()));
}

PlaceNode PlaceRig::NodeOf(uint32 piece) const noexcept {
    return PlaceNode{.label = servedPieces_[piece - 1].owner, .piece = piece};
}

PlaceSpot PlaceRig::LocalPiece(uint32 piece) const noexcept {
    return pieceCopies_[piece - 1].spot;
}

PlaceSpot PlaceRig::ServerPiece(uint32 piece) const noexcept {
    return servedPieces_[piece - 1].spot;
}

bool PlaceRig::IsPieceStarted(uint32 piece) const noexcept {
    return pieceCopies_[piece - 1].started;
}

ObjectHandle PlaceRig::PieceObject(uint32 piece) const noexcept {
    return pieceCopies_[piece - 1].object;
}

bool PlaceRig::IsPieceLive(uint32 piece) const noexcept {
    const ObjectHandle object = PieceObject(piece);
    const ObjectHandle root = copies_[servedPieces_[piece - 1].owner - 1].object;
    return !object.IsNull() && client.host.PhaseOf(root, object) != NetObjectPhase::Ending;
}

bool PlaceRig::IsPiecePlaced(uint32 piece) const noexcept {
    return IsPieceLive(piece) && IsPieceStarted(piece) && LocalPiece(piece) == ServerPiece(piece);
}

Guid PlaceRig::SelfField(uint32 piece) noexcept {
    return server.FieldId(servedPieces_[piece - 1].place.Handle(), "target");
}

Guid PlaceRig::ParentField(uint32 piece) noexcept {
    return server.FieldId(servedPieces_[piece - 1].place.Handle(), "spot");
}

bool PlaceRig::AttachPieceLocally(uint32 piece, const PlaceSpot& spot) noexcept {
    if (IsAbove(NodeOf(piece), PlaceNode{.label = spot.parent, .piece = spot.piece})) {
        return false;
    }

    pieceCopies_[piece - 1].spot = spot;
    return true;
}

void PlaceRig::KillPiece(uint32 piece) noexcept {
    OrphanPiece(piece);
    client.host.LosePart(copies_[servedPieces_[piece - 1].owner - 1].object, PieceObject(piece));
}

void PlaceRig::OrphanPiece(uint32 piece) noexcept {
    const auto orphan = [piece](PlaceSpot& spot) noexcept {
        if (spot.piece == piece) {
            spot.parent = 0;
            spot.piece = 0;
        }
    };
    for (Copy& copy : copies_) {
        orphan(copy.spot);
    }

    for (PieceCopy& copy : pieceCopies_) {
        orphan(copy.spot);
    }
}

bool PlaceRig::IsLivePart(uint32 label, ObjectHandle object) const noexcept {
    return !object.IsNull() &&
           client.host.PhaseOf(copies_[label - 1].object, object) != NetObjectPhase::Ending;
}

int32 PlaceRig::NumberIn(ObjectHandle object) noexcept {
    const auto held = client.registry.Resolve<Links>(client.host.access, object);
    const auto links = held ? held.Value().Get() : Result<Links*>::Failure(held.Error());
    return links ? links.Value()->spare.count : 0;
}

uint32 PlaceRig::PieceOf(ObjectHandle object) noexcept {
    const int32 number = object.IsNull() ? 0 : NumberIn(object);
    if (number <= 0) {
        return 0;
    }

    PieceCopy& copy = pieceCopies_[static_cast<usize>(number - 1)];
    if (copy.object != object) {
        copy = PieceCopy{.object = object}; // 처음 보거나 다시 만들었다
    }

    return static_cast<uint32>(number);
}

bool PlaceRig::IsJoinable(ObjectHandle object) noexcept {
    const uint32 piece = PieceOf(object);
    return piece != 0 ? IsPieceStarted(piece) && IsPieceLive(piece)
                      : !object.IsNull() && NumberIn(object) == LimbPiece;
}

uint32 PlaceRig::PartIndexOf(uint32 label, ObjectHandle object) const noexcept {
    const NetObjectId id = IdOf(label);
    for (usize part = 1; !object.IsNull() && part < client.replication.PartCount(id); ++part) {
        if (PartOf(label, part) == object) {
            return static_cast<uint32>(part);
        }
    }

    return 0;
}

usize PlaceRig::PlacePartOf(uint32 piece) noexcept {
    const NetObjectId id = IdOf(servedPieces_[piece - 1].owner);
    const ObjectHandle object = PieceObject(piece);
    for (usize part = FirstAddedPart; part < client.replication.PartCount(id); ++part) {
        const Refs* refs = client.Get<Refs>(id, part);
        if (refs != nullptr && !object.IsNull() && refs->target.Handle() == object) {
            return part;
        }
    }

    return 0;
}

PlaceRig::Received PlaceRig::ReceivedOfPiece(uint32 piece, usize part) noexcept {
    Received received;
    const NetObjectId id = IdOf(servedPieces_[piece - 1].owner);
    const Refs* refs = client.Get<Refs>(id, part);
    CHECK(refs != nullptr);
    if (refs == nullptr) {
        return received;
    }

    received.attached = (refs->spot.count & PieceAttached) != 0;
    received.spot.value = refs->spot.count / PieceValueScale;
    received.needsPart = refs->spot.parents.Size() > 1 &&
                         !client.replication.IsPlacementPartLost(id, part, ParentField(piece));
    received.part = received.needsPart ? refs->spot.parents[1].Handle() : ObjectHandle{};
    received.spot.parent = received.attached ? LabelOf(refs->spot.parents[0].Handle()) : 0;
    received.spot.piece = PieceOf(received.part);
    return received;
}

PlaceRig::Received PlaceRig::ReceivedOf(PlaceNode node) noexcept {
    if (node.piece == 0) {
        return ReceivedOf(node.label);
    }

    const usize part = PlacePartOf(node.piece);
    return part != 0 ? ReceivedOfPiece(node.piece, part)
                     : Received{.spot = LocalPiece(node.piece)}; // 받는 자리가 없다
}

NetPartsPlaced PlaceRig::PlaceParts(NetObjectId id, const NetFieldMask& parts) noexcept {
    const uint32 label = LabelOf(id);
    NetPartsPlaced placed;
    // 먼저 옮긴 것이 다른 것의 고리를 풀 수 있다.
    for (bool moved = true; moved;) {
        moved = false;
        placed.waiting = NetPlacementAnswer{};
        placed.failed = false;
        for (usize part = FirstAddedPart; part < client.replication.PartCount(id); ++part) {
            if (!parts.Test(part) || placed.done.Test(part)) {
                continue;
            }

            if (!IsLive(label)) {
                return NetPartsPlaced{.done = parts}; // 통지를 받은 코드가 없앴다
            }

            CHECK(!client.replication.Store().IsDirty(client.replication.StateOf(id, part)));
            const Refs* refs = client.Get<Refs>(id, part);
            CHECK(refs != nullptr);
            const uint32 piece = refs != nullptr ? PieceOf(refs->target.Handle()) : 0;
            if (piece == 0 && refs != nullptr && IsLivePart(label, refs->target.Handle())) {
                placed.failed = true; // 번호를 아직 쓰지 못했다
                continue;
            }

            if (piece == 0 || !IsPieceLive(piece)) {
                placed.done.Set(part);
                continue;
            }

            const Received received = ReceivedOfPiece(piece, part);
            const NetPlacementAnswer answer = Ask(NodeOf(piece), received, part);
            if (answer.state != NetPlacementState::Ready) {
                if (placed.waiting.state != NetPlacementState::Cycle) {
                    placed.waiting = answer;
                }

                continue;
            }

            if (placeFails || !OpenReleased(NodeOf(piece), received.spot)) {
                placed.failed = true;
                Note("stuck", piece);
                continue;
            }

            pieceCopies_[piece - 1].spot = received.spot;
            placed.done.Set(part);
            moved = true;
            Note("move", piece);
        }
    }

    return placed;
}

bool PlaceRig::HasPlace(ObjectHandle object) noexcept {
    const auto held = client.registry.Resolve<Links>(client.host.access, object);
    return held && held.Value().Get();
}

NetPlacementAnswer PlaceRig::PartPlacementOf(NetObjectId id, ObjectHandle object) noexcept {
    ++askedParts;
    const uint32 label = LabelOf(id);
    const uint32 number = PartIndexOf(label, object);
    // 자리를 담은 것이면 그것이 옮길 조각을 묻는 것이다.
    const Refs* refs = number >= FirstAddedPart ? client.Get<Refs>(id, number) : nullptr;
    const uint32 piece = PieceOf(refs != nullptr ? refs->target.Handle() : object);
    CHECK((refs != nullptr || piece == 0 || !IsPieceStarted(piece)));
    if (piece != 0 && !IsPieceLive(piece)) {
        return NetPlacementAnswer{};
    }

    if (const usize part = piece != 0 ? PlacePartOf(piece) : 0; part != 0) {
        CHECK(NodeOf(piece).label == label);
        return Ask(NodeOf(piece), ReceivedOfPiece(piece, part), part);
    }

    // 받은 자리가 없으면 자기 객체에 딸렸다.
    return IsFinished(label)
               ? NetPlacementAnswer{}
               : NetPlacementAnswer{.state = NetPlacementState::Missing, .blocker = id};
}

bool PlaceRig::HoldParts(NetObjectId id, const NetFieldMask& parts) noexcept {
    bool dropped = false;
    for (usize part = FirstAddedPart; part < client.replication.PartCount(id); ++part) {
        const Refs* refs = parts.Test(part) ? client.Get<Refs>(id, part) : nullptr;
        const uint32 piece = refs != nullptr ? PieceOf(refs->target.Handle()) : 0;
        if (piece == 0 || !IsPieceLive(piece) || !IsPieceStarted(piece)) {
            continue;
        }

        PlaceSpot& spot = pieceCopies_[piece - 1].spot;
        const Received received = ReceivedOfPiece(piece, part);
        const PlaceSpot wanted = received.spot;
        if (Ask(NodeOf(piece), received, part).state != NetPlacementState::Ready &&
            spot.parent != 0 && (spot.parent != wanted.parent || spot.piece != wanted.piece)) {
            spot.parent = 0;
            spot.piece = 0;
            dropped = true;
            Note("drop", piece);
        }
    }

    return dropped;
}

} // namespace rocks::net::test
