#include "NetPlacedLinkTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Assert.h>
#include <Core/Move.h>
#include <NetReplication/NetStateText.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/Private/LevelStripAccess.h>
#include <WorldTestFixtures/PlacedSwitchFixture.generated.h>
#include <stdio.h>

namespace rocks::net::test {

using world_fixture::PlacedSwitch;
using world_fixture::PlacedWire;

namespace {

constexpr int32 NearCell = 1;
constexpr int32 FarCell = 2;

void AddSwitch(World& author, SavedLevel& saved, ObjectHandle level) noexcept {
    SpawnParams params;
    params.level = level;
    auto actor = author.SpawnActor<PlacedSwitch>(params);
    REQUIRE(actor);
    CHECK(author.With<PlacedSwitch>(actor.Value(), [](PlacedSwitch& value) noexcept {
        CHECK(value.doors.TryResize(SwitchLink::DoorCount));
        return value.SetReplicated(true);
    }));
    saved.extra = author.GetEntityId(actor.Value());
}

template <class T>
Guid FieldOf(StringView name) noexcept {
    for (const FieldSchema& field : TypeOf<T>().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return field.id;
        }
    }

    CHECK(false);
    return Guid{};
}

void AddLink(Array<LevelEntityLink>& rows, ObjectHandle referrer, const Guid& target,
             const SavedLink& link) noexcept {
    LevelEntityLink row(rows.GetAllocator());
    row.referrer = WeakObjectRef<Object>(referrer);
    LevelExpandedReferenceStep step;
    step.field = FieldOf<PlacedSwitch>(link.field);
    step.indexed = link.index >= 0;
    step.index = step.indexed ? static_cast<uint32>(link.index) : 0;
    CHECK(row.path.TryPushBack(step));
    if (step.indexed) {
        CHECK(row.counts.TryPushBack(SwitchLink::DoorCount));
    }

    if (!link.member.IsEmpty()) {
        LevelExpandedReferenceStep inner;
        inner.field = FieldOf<PlacedWire>(link.member);
        CHECK(row.path.TryPushBack(inner));
    }

    row.target.entity = target;
    CHECK(rows.TryPushBack(Move(row)));
}

// name 필드의 값을 쓴 글이다. 없으면 비어 있다.
StringView ValueIn(StringView text, StringView name) noexcept {
    char label[32];
    FixedStringBuilder start{Span<char>(label)};
    start.AppendFormat(" {} = ", name);
    const usize at = text.Find(start.View(), StringComparison::CaseSensitive);
    if (at == StringView::NotFound) {
        return {};
    }

    const usize from = at + start.View().ByteCount();
    const StringView rest = text.SliceBytes(from, text.ByteCount() - from);
    const usize end = rest.Find(" @", StringComparison::CaseSensitive);
    return end == StringView::NotFound ? StringView() : rest.SliceBytes(0, end);
}

} // namespace

SwitchLink::SwitchLink(bool playing, SavedLevel::Edit farEdit,
                       SavedLevel::Edit farClientEdit) noexcept
    : PlacementLink(playing), logs(server.allocator),
      near(server.allocator, server.types, &AddSwitch, nullptr, 2),
      far(server.allocator, server.types, farEdit, farClientEdit, 3) {
    client.Open({.warnClientWrites = true, .verifyPlaced = true});
}

ObjectHandle SwitchLink::OpenNear(Side side, Span<const SavedLink> links) noexcept {
    World& world = In(side);
    const ObjectHandle level = near.Adopt(world, TypesIn(side), {.cell = NearCell});
    const ObjectHandle referrer = Switch(side);
    CHECK(world.With<Level>(level, [&](Level& owner) noexcept {
        for (const SavedLink& link : links) {
            AddLink(rocks::detail::LevelStripAccess::EntityLinks(owner), referrer,
                    far.entities[LevelDormant], link);
        }
    }));
    CHECK(world.AdoptEntityLinks(level));
    CHECK(world.NotifyLevelAdoptionFinished(level));
    return level;
}

ObjectHandle SwitchLink::AdoptFar(Side side) noexcept {
    return far.Adopt(In(side), TypesIn(side), {.cell = FarCell});
}

ObjectHandle SwitchLink::OpenFar(Side side) noexcept {
    const ObjectHandle level = AdoptFar(side);
    CHECK(In(side).AdoptEntityLinks(level));
    CHECK(In(side).NotifyLevelAdoptionFinished(level));
    return level;
}

void SwitchLink::OpenAll() noexcept {
    for (const Side side : {Side::Server, Side::Client}) {
        CHECK((!OpenNear(side).IsNull() && !OpenFar(side).IsNull()));
    }
}

PlacedSwitch& SwitchLink::Get(Side side) noexcept {
    PlacedSwitch* found = nullptr;
    // 시험은 파괴와 회수 사이에 이 참조를 들고 있지 않는다.
    CHECK(In(side).With<PlacedSwitch>(Switch(side),
                                      [&](PlacedSwitch& value) noexcept { found = &value; }));
    ROCKS_ASSERT(found != nullptr);
    return *found;
}

void SwitchLink::Point(ObjectHandle target) noexcept {
    Get(Side::Server).door = WeakObjectRef<Object>(target);
    MarkField(Server(), Switch(Side::Server), "door");
}

ObjectHandle SwitchLink::Expected(ObjectHandle there) noexcept {
    const ObjectHandle actor = Server().GetOwningActor(there);
    if (there.IsNull() || actor.IsNull() || Server().IsPendingDestroy(actor) ||
        Server().IsPendingDestroy(there)) {
        return {};
    }

    ObjectHandle here;
    if (there != actor && !server.Server().FindReference(there).IsNull()) {
        here = RemoteOf(there); // 부분에는 자기 번호가 있다
        return here.IsNull() || Client().IsPendingDestroy(here) ? ObjectHandle{} : here;
    }

    if (server.Has(actor)) {
        here = client.Find(server.Find(actor));
    } else if (Server().IsActorPlacedInNetLevel(actor) && !Server().IsActorGoneOnClients(actor)) {
        here = Client().FindActorByEntityId(Server().GetEntityId(actor));
    }

    if (there != actor && !here.IsNull()) {
        const uint16 index = Server().GetPlacedIndex(there);
        here = index != 0 ? Client().FindPlacedComponent(here, index) : ObjectHandle{};
    }

    return here.IsNull() || Client().IsPendingDestroy(here) ? ObjectHandle{} : here;
}

bool SwitchLink::Agrees() noexcept {
    const PlacedSwitch& there = Get(Side::Server);
    const PlacedSwitch& here = Get(Side::Client);
    bool same = here.doors.Size() == there.doors.Size();
    const auto compare = [&](const char* name, const WeakObjectRef<Object>& left,
                             const WeakObjectRef<Object>& right) noexcept {
        const ObjectHandle expected = Expected(left.Handle());
        if (right.Handle() != expected) {
            printf("  %s refers to %u, not to %u (%u on the server)\n", name, right.Handle().slot,
                   expected.slot, left.Handle().slot);
            same = false;
        }
    };
    compare("door", there.door, here.door);
    compare("wire", there.wire.target, here.wire.target);
    for (usize index = 0; same && index < there.doors.Size(); ++index) {
        compare("doors", there.doors[index], here.doors[index]);
    }

    const NetObjectId id = server.Find(Switch(Side::Server));
    StringBuilder<4096> left(server.allocator);
    StringBuilder<4096> right(server.allocator);
    CHECK(server.Server().DescribeObject(id, {}, NetValueContext{}, left));
    CHECK(client.receiver->Replication().DescribeObject(id, {}, right));
    for (const StringView field : {StringView("door"), StringView("doors"), StringView("wire")}) {
        const StringView said = ValueIn(right.View(), field);
        // 받은 적이 없는 필드는 견줄 것이 없다.
        if (!said.IsEmpty() && !(said == ValueIn(left.View(), field))) {
            printf("  the server says\n%.*s\n  and the client\n%.*s\n",
                   static_cast<int>(left.View().ByteCount()), left.View().Data(),
                   static_cast<int>(right.View().ByteCount()), right.View().Data());
            same = false;
        }
    }

    return same;
}

void SwitchLink::Sync(uint32 steps) noexcept {
    Settle(steps);
    server.replication->VerifyDirty(1);
}

} // namespace rocks::net::test
