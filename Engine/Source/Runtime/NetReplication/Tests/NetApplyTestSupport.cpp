#include "NetApplyTestSupport.h"

#include <Core/Diagnostics/Log.h>
#include <Object/NetApplyContext.h>

namespace rocks::net::test {

using namespace reflection_fixture;

namespace {

StringView NameOf(HostCall call) noexcept {
    switch (call) {
    case HostCall::Spawn:
        return "spawn";
    case HostCall::Finish:
        return "finish";
    case HostCall::Destroy:
        return "destroy";
    case HostCall::SpawnSubobject:
        return "part";
    case HostCall::FinishSubobject:
        return "finishPart";
    case HostCall::DestroySubobject:
        return "destroyPart";
    case HostCall::Detach:
        return "detach";
    case HostCall::Bind:
        return "bind";
    case HostCall::Unbind:
        return "unbind";
    case HostCall::SetRole:
        return "role";
    case HostCall::RoleChanged:
        return "told";
    }

    return "";
}

} // namespace

ApplyRig::ApplyRig(ReplicationTypes& types_, Allocator* objects,
                   const NetServerReplicationDesc& desc,
                   const NetClientReplicationDesc& clientDesc) noexcept
    : types(types_), server(types_, desc), client(types_, clientDesc, objects),
      trace(types_.allocator), known_(types_.allocator), served_(types_.allocator),
      parts_(types_.allocator) {
    auto added = server.replication.AddConnection(0);
    REQUIRE(added);
    connection = added.Value();
    auto lease = types.types.Acquire(TypeIdOf<Listener>());
    REQUIRE(lease);
    type_ = Move(lease.Value());
    client.host.onCallUser = this;
    client.host.onCall = [](void* user, HostCall call, NetObjectId id) noexcept {
        static_cast<ApplyRig*>(user)->OnHost(call, id);
    };
}

ApplyRig::~ApplyRig() {
    client.host.onCall = nullptr;
}

NetObjectId ApplyRig::Add(uint32 baseSubobjects) noexcept {
    Served served;
    served.root = server.Make<Listener>();
    NetBasePart subobjects[2];
    for (uint32 part = 0; part < baseSubobjects; ++part) {
        served.base[part] = server.Make<ReplicatedWriter>();
        subobjects[part].object = served.base[part].Handle();
    }

    auto id = server.replication.Register(
        {.root = served.root.Handle(),
         .subobjects = Span<const NetBasePart>(subobjects, baseSubobjects)},
        server.context);
    CHECK(id);
    served.id = id.Value();
    CHECK(served_.TryPushBack(Move(served)));
    return id.Value();
}

ApplyRig::Listener& ApplyRig::AddPart(NetObjectId id) noexcept {
    auto part = server.Make<Listener>();
    CHECK(server.replication.AddSubobject(id, part.Handle(), server.context));
    CHECK(parts_.TryPushBack(Move(part)));
    return server.Get(parts_.Last());
}

ObjectHandle ApplyRig::ServerHandle(NetObjectId id) const noexcept {
    for (const Served& served : served_) {
        if (served.id == id) {
            return served.root.Handle();
        }
    }

    return ObjectHandle{};
}

ApplyRig::Listener& ApplyRig::Server(NetObjectId id) noexcept {
    auto borrow = server.registry.Resolve<Listener>(server.access, ServerHandle(id));
    CHECK(borrow);
    return *borrow.Value().Get().Value();
}

ObjectHandle ApplyRig::ClientHandle(uint32 label) const noexcept {
    // 번호를 다시 쓰면 뒤의 것이다.
    for (usize index = known_.Size(); index != 0; --index) {
        if (known_[index - 1].label == label) {
            return known_[index - 1].object;
        }
    }

    return ObjectHandle{};
}

ApplyRig::Listener* ApplyRig::Client(uint32 label) noexcept {
    return FindClient(ClientHandle(label));
}

ApplyRig::Listener* ApplyRig::FindClient(ObjectHandle object) noexcept {
    const auto borrow = client.registry.Resolve<Listener>(client.host.access, object);
    const auto found = borrow ? borrow.Value().Get() : Result<Listener*>::Failure(borrow.Error());
    return found ? found.Value() : nullptr;
}

void ApplyRig::SetItems(NetObjectId id, Span<const int32> values) noexcept {
    Listener& object = Server(id);
    object.items.Clear();
    for (const int32 value : values) {
        REQUIRE(object.items.TryPushBack(value));
    }
}

void ApplyRig::SetPair(NetObjectId id, usize member, ObjectHandle target) noexcept {
    auto held = server.registry.Resolve<Listener>(server.access, ServerHandle(id));
    REQUIRE(held);
    REQUIRE(server.registry.SetReference(server.access, ServerHandle(id), Server(id).pair[member],
                                         target));
}

void ApplyRig::AddLink(NetObjectId id, int32 key, ObjectHandle target) noexcept {
    auto held = server.registry.Resolve<Listener>(server.access, ServerHandle(id));
    REQUIRE(held);
    REQUIRE(server.registry.SetMapReference(server.access, ServerHandle(id), Server(id).links, key,
                                            target));
}

void ApplyRig::SetSparks(NetObjectId id, Span<const int32> heats) noexcept {
    Listener& object = Server(id);
    object.sparks.Clear();
    for (const int32 heat : heats) {
        ReplicatedSpark spark;
        spark.heat = heat;
        REQUIRE(object.sparks.TryPushBack(spark));
    }

    server.Mark(ServerHandle(id), "sparks");
}

void ApplyRig::Write(TestPacket& packet) noexcept {
    server.Pass();
    WritePacket(server, connection, packet, NetMaxBodyBytes);
    CHECK(!packet.more);
}

ErrorCode ApplyRig::Read(const TestPacket& packet) noexcept {
    if (packet.bytes == 0) {
        return ErrorCode::None;
    }

    const ErrorCode error = ReadPacket(client, packet.Body());
    Resolve(server, connection, packet, error == ErrorCode::None);
    return error;
}

ErrorCode ApplyRig::Exchange() noexcept {
    TestPacket packet;
    Write(packet);
    return Read(packet);
}

void ApplyRig::Settle() noexcept {
    for (uint32 round = 0; round < 6; ++round) {
        CHECK(Exchange() == ErrorCode::None);
    }

    CHECK(server.replication.IsSettled(connection));
}

bool ApplyRig::Traced(StringView expected) noexcept {
    const bool same = trace.View() == expected;
    if (!same) {
        Log::Error(LogCategory{"NetTest"}, "Expected {Expected}", expected);
        Log::Error(LogCategory{"NetTest"}, "But got  {Actual}", trace.View());
    }

    trace.Clear();
    return same;
}

uint32 ApplyRig::Count(StringView entry) const noexcept {
    const StringView all = trace.View();
    uint32 count = 0;
    for (usize start = 0; start < all.ByteCount();) {
        usize end = start;
        while (end < all.ByteCount() && all.Data()[end] != ' ') {
            ++end;
        }

        count += StringView(all.Data() + start, end - start) == entry ? 1 : 0;
        start = end + 1;
    }

    return count;
}

uint32 ApplyRig::LabelOf(ObjectHandle object) const noexcept {
    for (const Known& known : known_) {
        if (known.object == object) {
            return known.label;
        }
    }

    return 0;
}

StringView ApplyRig::FieldName(Guid field) const noexcept {
    for (const FieldSchema& candidate : type_.Schema().fields) {
        if (candidate.id == field) {
            return StringView(candidate.name.Data(), candidate.name.Size());
        }
    }

    return "unknown";
}

void ApplyRig::Listen(Listener& listener, ObjectHandle object) noexcept {
    listener.user = this;
    listener.onCall = [](void* user, Listener& self, const ReplicatedCall& made) noexcept {
        auto& rig = *static_cast<ApplyRig*>(user);
        rig.Note(ApplyEvent{.name = made.name,
                            .label = rig.LabelOf(self.Handle()),
                            .self = &self,
                            .call = &made},
                 true);
    };
    if (shortage != nullptr) {
        ++shortage->paused;
    }

    CHECK(client.registry.TrySubscribeAll(
        client.host.access, object,
        FieldChangeDelegate::CreateLambda([this](ObjectHandle changed, Guid field) noexcept {
            char name[32] = "Heard.";
            usize length = 6;
            for (const char letter : FieldName(field)) {
                name[length++] = letter;
            }

            const uint32 label = LabelOf(changed);
            Note(ApplyEvent{.name = StringView(name, length),
                            .label = label,
                            .self = FindClient(changed)},
                 true);
        })));

    if (shortage != nullptr) {
        --shortage->paused;
    }
}

void ApplyRig::OnHost(HostCall call, NetObjectId id) noexcept {
    uint32 label = id.Index();
    if (call == HostCall::Spawn || call == HostCall::SpawnSubobject) {
        if (call == HostCall::SpawnSubobject) {
            label = id.Index() * partLabels + 1;
            while (!ClientHandle(label).IsNull()) {
                ++label;
            }
        }

        const ObjectHandle object = client.host.lastMade;
        REQUIRE(known_.TryPushBack(Known{.label = label, .object = object}));
        if (Listener* listener = Client(label); listener != nullptr) {
            Listen(*listener, object);
        }
    }

    Note(ApplyEvent{.name = NameOf(call), .label = label}, false);
}

void ApplyRig::Note(const ApplyEvent& event, bool field) noexcept {
    const NetApplyContext& context = NetApplyContext::Current();
    if (field) {
        Guid id;
        for (const FieldSchema& candidate : type_.Schema().fields) {
            if (event.name.EndsWith(StringView(candidate.name.Data(), candidate.name.Size()))) {
                id = candidate.id;
            }
        }

        const bool own = context.IsFor(ClientHandle(event.label), id);
        CHECK(trace.TryAppend(!own ? "~" : context.kind == NetApplyKind::Initial ? "*" : ""));
    } else {
        CHECK(context.kind == NetApplyKind::None);
    }

    CHECK(trace.TryAppend(event.name));
    CHECK(trace.TryAppend(":"));
    char digits[10];
    usize first = sizeof(digits);
    for (uint32 rest = event.label; rest != 0 || first == sizeof(digits); rest /= 10) {
        digits[--first] = static_cast<char>('0' + rest % 10);
    }

    CHECK(trace.TryAppend(StringView(digits + first, sizeof(digits) - first)));
    CHECK(trace.TryAppend(field && context.beforeBeginPlay ? "^ " : " "));
    (void)onEvent.ExecuteIfBound(event);
}

} // namespace rocks::net::test
