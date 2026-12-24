#include "NetReplicationLastValues.h"

#include <Core/Diagnostics/Log.h>
#include <Object/ObjectRegistry.h>

namespace rocks::net::test {

namespace {

using namespace reflection_fixture;

// 시험이 쓰는 키는 이보다 작다. map의 순서는 양쪽이 다를 수 있어 키 순서로 돈다.
constexpr int32 MaxNamedKeys = 32;

// 루트의 참조를 정해진 순서로 돈다. closed인 필드는 뺀다. visit(ObjectHandle, int32 number).
template <class Visitor>
void VisitTargets(const ReplicatedReferences& root, StringView, Visitor&& visit) noexcept {
    visit(root.target.Handle(), 0);
    for (usize index = 0; index < root.members.Size(); ++index) {
        visit(root.members[index].Handle(), 0);
    }

    for (int32 key = 0; key < MaxNamedKeys; ++key) {
        if (const WeakObjectRef<Object>* target = root.named.Find(key); target != nullptr) {
            visit(target->Handle(), key);
        }
    }
}

template <class Visitor>
void VisitTargets(const ReplicatedLinks& root, StringView closed, Visitor&& visit) noexcept {
    visit(root.target.Handle(), 0);
    for (usize index = 0; closed != StringView("members") && index < root.members.Size(); ++index) {
        visit(root.members[index], 0);
    }

    for (int32 key = 0; key < MaxNamedKeys; ++key) {
        if (const ObjectHandle* target = root.named.Find(key); target != nullptr) {
            visit(*target, key);
        }
    }

    for (usize index = 0; index < root.slots.Size(); ++index) {
        visit(root.slots[index].item.Handle(), root.slots[index].count);
    }

    visit(root.pair[0].Handle(), 0);
    visit(root.pair[1].Handle(), 0);
    visit(root.spare.item.Handle(), root.spare.count);
    for (const auto& item : root.byKind.View()) {
        visit(item.value, 0);
    }
}

template <class Visitor>
void VisitRootTargets(ObjectRegistry& registry, const ObjectAccessContext& access,
                      ObjectHandle root, StringView closed, Visitor&& visit) noexcept {
    if (auto references = registry.Resolve<ReplicatedReferences>(access, root)) {
        VisitTargets(*references.Value().Get().Value(), closed, visit);
    } else if (auto links = registry.Resolve<ReplicatedLinks>(access, root)) {
        VisitTargets(*links.Value().Get().Value(), closed, visit);
    }
}

// 서버가 이 번호를 아직 쓰는지다.
bool IsOnServer(ServerSide& server, const NetObjectReference& reference) noexcept {
    const Span<const NetObjectPart> parts = server.replication.Parts(reference.object);
    for (usize part = 0; part < parts.Size(); ++part) {
        const uint32 number = parts[part].serial != 0
                                  ? NetObjectReference::AddedPart + parts[part].serial
                                  : static_cast<uint32>(part);
        if (number == reference.part) {
            return !parts[part].object.IsNull();
        }
    }

    return false;
}

} // namespace

LastValues::LastValues(ServerSide& server, NetObjectId id, const TestScope& scope) noexcept
    : parts_(NetAllocator()), targets_(NetAllocator()), id_(id),
      owner_(server.replication.OwnerOf(id)), controller_(server.replication.ControllerOf(id)),
      closed_(scope.closed) {
    for (const NetObjectPart& part : server.replication.Parts(id)) {
        auto live = server.registry.Resolve<Object>(server.access, part.object);
        if (!live) {
            // 한 번이라도 담았으면 그 값으로 남는다. 잃은 부분이면 빠지고, 더한 것이면 자리도
            // 없어진다.
            const NetStateRef held = part.object.IsNull()
                                         ? NetStateRef{}
                                         : server.replication.Capture().Find(part.object);
            const bool present =
                held.IsValid() && server.replication.Store().Creation(held) != NetRevisionPending;
            if (present || part.serial == 0) {
                CHECK(parts_.TryPushBack(Part{.present = present}));
            }

            continue;
        }

        const SharedPtr<const NetTypeSchema>& type =
            server.replication.Store().Type(server.replication.Capture().Find(part.object));
        auto added = store_.Add(type, part.object);
        REQUIRE((added && parts_.TryPushBack(Part{.ref = added.Value(), .present = true})));
        const Object& object = *live.Value().Get().Value();
        for (usize field = 0; field < type->Schema().Fields().Size(); ++field) {
            if (!type->Schema().FieldNode(field).hasObjects) {
                CHECK(type->Schema().Quantize(field, type->Value(object, field),
                                              store_.State(added.Value()), server.context));
            }
        }
    }

    REQUIRE(!parts_.IsEmpty());
    if (!parts_[0].ref.IsValid()) {
        return;
    }

    VisitRootTargets(
        server.registry, server.access, store_.Object(parts_[0].ref), closed_,
        [&](ObjectHandle object, int32 number) noexcept {
            CHECK(targets_.TryPushBack(Target{server.replication.FindReference(object), number}));
        });
}

bool LastValues::AreKeptBy(ServerSide& server, ClientSide& client, uint32 connection,
                           bool allied) const noexcept {
    const auto differ = [&](StringView what, usize at) noexcept {
        Log::Error(LogCategory{"NetTest"}, "Object {Index} on connection {Connection}: {What} {At}",
                   id_.Index(), connection, what, at);
        return false;
    };
    if (client.replication.PartCount(id_) != parts_.Size()) {
        return differ("wrong part count", client.replication.PartCount(id_));
    }

    for (usize part = 0; part < parts_.Size(); ++part) {
        const NetStateRef mine = parts_[part].ref;
        const NetStateRef theirs = client.replication.StateOf(id_, part);
        if (parts_[part].present != theirs.IsValid()) {
            return differ("missing or extra part", part);
        }

        if (!mine.IsValid()) {
            continue;
        }

        const NetTypeSchema& type = *store_.Type(mine);
        const NetSchema& schema = type.Schema();
        auto kept = client.registry.Resolve<Object>(client.host.access,
                                                    client.replication.Store().Object(theirs));
        if (!kept || client.replication.Store().Type(theirs)->Type().Id() != type.Type().Id()) {
            return differ("wrong object for part", part);
        }

        const Object& object = *kept.Value().Get().Value();
        const NetFieldMask visible =
            connection == owner_ ? schema.OwnerFields() : schema.OtherFields();
        for (usize field = 0; field < schema.Fields().Size(); ++field) {
            const NetSchemaField& entry = schema.Fields()[field];
            // 관찰자가 받는 예측 필드는 정밀도가 다르고, 참조는 아래에서 본다.
            if (!visible.Test(field) || schema.FieldNode(field).hasObjects ||
                (entry.predicted && connection != controller_) ||
                (entry.group != NetSchemaField::NoGroup && !allied) ||
                (part == 0 && entry.name == closed_)) {
                continue;
            }

            const auto matches = schema.Matches(field, type.Value(object, field),
                                                store_.State(mine), client.context);
            if (!matches || !matches.Value()) {
                return differ(entry.name, part);
            }
        }
    }

    usize next = 0;
    bool same = true;
    VisitRootTargets(
        client.registry, client.host.access, client.replication.Find(id_), closed_,
        [&](ObjectHandle object, int32 number) noexcept {
            if (next == targets_.Size()) {
                same = false;
                return;
            }

            const Target& target = targets_[next++];
            const ObjectHandle expected = client.replication.Find(target.object);
            // 대상이 먼저 없어졌으면 null이다. 대상을 먼저 놓았으면 놓은 객체를 가리킨
            // 채일 수 있다.
            const bool right =
                target.number == number &&
                (object == expected || (object.IsNull() && !IsOnServer(server, target.object)) ||
                 (expected.IsNull() && client.host.IsDetached(object)));
            if (!right && same) {
                Log::Error(LogCategory{"NetTest"},
                           "Target {At}: slot {Slot} is held for object {Index} part {Part} at "
                           "slot {Expected}, on the server {OnServer}, numbers {Number} {Mine}",
                           next - 1, object.slot, target.object.object.Index(), target.object.part,
                           expected.slot, IsOnServer(server, target.object), number, target.number);
            }

            same = same && right;
        });
    return (same && next == targets_.Size()) || differ("wrong reference", next);
}

} // namespace rocks::net::test
