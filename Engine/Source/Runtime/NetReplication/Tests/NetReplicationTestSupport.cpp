#include "NetReplicationTestSupport.h"

#include "NetStateNoteChecks.h"

#include <ReflectionTestFixtures/RpcFixture.generated.h>
#include <Core/Diagnostics/Log.h>
#include <CoreTypeBindings/CoreTypeBindings.module.generated.h>
#include <Platform/Memory.h>

namespace rocks::net::test {

using namespace reflection_fixture;

namespace {

RegistryOptions NamedBy(NamePool& names) noexcept {
    RegistryOptions options;
    options.names = &names;
    return options;
}

LogSystemConfig SyncLogs() noexcept {
    LogSystemConfig config;
    config.mode = LogMode::Sync;
    return config;
}

} // namespace

LogCounter::LogCounter(Allocator& allocator, String* text) noexcept
    : text_(text), logs_(allocator, SyncLogs()) {
    REQUIRE(logs_.AddSink(*this));
    REQUIRE(logs_.Start());
}

Result<void> LogCounter::Write(const LogEvent& event) noexcept {
    const bool ours = event.category == StringView("NetRepl");
    warnings += ours && event.level == LogLevel::Warning;
    errors += ours && event.level == LogLevel::Error;
    if (ours && text_ != nullptr) {
        CHECK(text_->TryAppend(event.message));
        CHECK(text_->TryAppend("\n"));
    }

    return Result<void>::Success();
}

ReplicationTypes::ReplicationTypes() noexcept
    : names(allocator), types(allocator), bindings(types, allocator) {
    REQUIRE(names.Initialize());
    REQUIRE(TryRegisterNetReplicationStats());
    REQUIRE(generated::CoreTypeBindings::RegisterModuleTypes(bindings));
    REQUIRE(GeneratedType<ReplicatedStance>::Register(types));
    REQUIRE(GeneratedType<ReplicatedHit>::Register(types));
    REQUIRE(GeneratedType<ReplicatedModel>::Register(types));
    REQUIRE(GeneratedType<ReplicatedWriter>::Register(types));
    REQUIRE(GeneratedType<ReplicatedPose>::Register(types));
    REQUIRE(GeneratedType<ReplicatedStep>::Register(types));
    REQUIRE(GeneratedType<ReplicatedMover>::Register(types));
    REQUIRE(GeneratedType<ReplicatedRunner>::Register(types));
    REQUIRE(GeneratedType<ReplicatedShown>::Register(types));
    auto child = GeneratedType<ReplicatedWriterChild>::Register(types);
    REQUIRE(child);
    childToken = child.Value();
    REQUIRE(GeneratedType<ReplicatedInventory>::Register(types));
    REQUIRE(GeneratedType<ReplicatedBulk>::Register(types));
    auto modelChild = GeneratedType<ReplicatedModelChild>::Register(types);
    REQUIRE(modelChild);
    modelChildToken = modelChild.Value();
    REQUIRE(GeneratedType<ReplicatedReferences>::Register(types));
    REQUIRE(GeneratedType<ReplicatedSpot>::Register(types));
    REQUIRE(GeneratedType<ReplicatedPlace>::Register(types));
    REQUIRE(GeneratedType<ReplicatedSlot>::Register(types));
    REQUIRE(GeneratedType<ReplicatedLinks>::Register(types));
    auto linksChild = GeneratedType<ReplicatedLinksChild>::Register(types);
    REQUIRE(linksChild);
    linksChildToken = linksChild.Value();
    REQUIRE(GeneratedType<ReplicatedSpark>::Register(types));
    REQUIRE(GeneratedType<ReplicatedCargo>::Register(types));
    REQUIRE(GeneratedType<ReplicatedListener>::Register(types));
    REQUIRE(GeneratedType<RpcModel>::Register(types));
    auto rpcChild = GeneratedType<RpcModelChild>::Register(types);
    REQUIRE(rpcChild);
    rpcChildToken = rpcChild.Value();
    REQUIRE(GeneratedType<RpcCommands>::Register(types));
    REQUIRE(GeneratedType<RpcEvents>::Register(types));
    const TypeId ids[] = {TypeIdOf<ReplicatedModel>(),
                          TypeIdOf<ReplicatedWriter>(),
                          TypeIdOf<ReplicatedMover>(),
                          TypeIdOf<ReplicatedRunner>(),
                          TypeIdOf<ReplicatedShown>(),
                          TypeIdOf<ReplicatedWriterChild>(),
                          TypeIdOf<ReplicatedInventory>(),
                          TypeIdOf<ReplicatedBulk>(),
                          TypeIdOf<ReplicatedModelChild>(),
                          TypeIdOf<ReplicatedReferences>(),
                          TypeIdOf<ReplicatedPlace>(),
                          TypeIdOf<ReplicatedLinks>(),
                          TypeIdOf<ReplicatedListener>(),
                          TypeIdOf<RpcModel>(),
                          TypeIdOf<RpcModelChild>(),
                          TypeIdOf<RpcCommands>(),
                          TypeIdOf<RpcEvents>()};
    constexpr usize Count = sizeof(ids) / sizeof(ids[0]);
    SharedPtr<const NetTypeSchema> found[Count];
    for (usize index = 0; index < Count; ++index) {
        auto lease = types.Acquire(ids[index]);
        REQUIRE(lease);
        auto schema = schemas.Find(lease.Value());
        REQUIRE(schema);
        found[index] = schema.Value();
    }

    auto made = NetSchemaTable::TryMake(found);
    REQUIRE(made);
    table = Move(made.Value());
}

RegistryHost::RegistryHost(ObjectRegistry& registry_, Allocator& allocator) noexcept
    : registry(registry_), access(registry_.OwnerAccess()),
      firstPart(TypeIdOf<reflection_fixture::ReplicatedWriter>()), otherParts(firstPart),
      allocator_(allocator), made_(allocator) {
}

Result<void> RegistryHost::Spawn(const NetSpawnRequest& request,
                                 Span<ObjectHandle> parts) noexcept {
    ++spawnCalls;
    lastOrigin.Reset();
    if (!request.origin.IsNull()) {
        CHECK(request.origin.IsValid());
        auto kept = UniquePtr<NetKeptOrigin>::TryMake(allocator_, allocator_);
        if (!kept || !kept.Value()->TryAssign(request.origin)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        lastOrigin = Move(kept.Value());
        if (request.origin.prefab == loadingPrefab) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }
    }

    if (spawnError != ErrorCode::None) {
        return Result<void>::Failure(spawnError);
    }

    Made made(allocator_);
    for (usize part = 0; part < parts.Size(); ++part) {
        const TypeId type = part == 0 ? request.type : part == 1 ? firstPart : otherParts;
        auto created = registry.NewObject<Object>(access, type, {}, {});
        if (!created) {
            return Result<void>::Failure(created.Error());
        }

        parts[part] = created.Value().Handle();
        if (auto pushed = made.parts.TryPushBack(Move(created.Value())); !pushed) {
            return pushed;
        }
    }

    made.root = parts[0];
    made.role = request.role;
    made.owned = request.owned;
    lastMade = made.root;
    lastOwned = request.owned;
    lastRole = request.role;
    ++spawned;
    auto pushed = made_.TryPushBack(Move(made));
    Tell(HostCall::Spawn, request.id);
    return pushed;
}

Result<NetFinishResult> RegistryHost::FinishSpawn(NetObjectId id, ObjectHandle root) noexcept {
    ++finished;
    lastFinished = root;
    Made* made = FindMade(root);
    // 시작하기 전에 게임이 없앤 객체에도 온다(NetObjectHost의 계약).
    if (made != nullptr) {
        CHECK(!made->finished);
        made->finished = true;
    }

    Tell(HostCall::Finish, id);
    if (finishError != ErrorCode::None) {
        Lose(root);
        return Result<NetFinishResult>::Failure(finishError);
    }

    made = FindMade(root);
    for (usize part = made != nullptr ? made->parts.Size() : 0; part > 1; --part) {
        if (lost.Test(part - 1)) {
            LosePart(root, made->parts[part - 1].Handle());
        }
    }

    return Result<NetFinishResult>::Success(NetFinishResult{lost});
}

void RegistryHost::Tell(HostCall call, NetObjectId id) noexcept {
    if (onCall != nullptr) {
        onCall(onCallUser, call, id);
    }
}

const RegistryHost::Made* RegistryHost::FindMade(ObjectHandle root) const noexcept {
    for (const Made& made : made_) {
        if (made.root == root) {
            return &made;
        }
    }

    return nullptr;
}

RegistryHost::Made* RegistryHost::FindMade(ObjectHandle root) noexcept {
    return const_cast<Made*>(static_cast<const RegistryHost*>(this)->FindMade(root));
}

Result<ObjectHandle> RegistryHost::SpawnSubobject(NetObjectId id, ObjectHandle root,
                                                  TypeId type) noexcept {
    if (subobjectError != ErrorCode::None) {
        return Result<ObjectHandle>::Failure(subobjectError);
    }

    if (refusedType != TypeId{} && type == refusedType) {
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    Made* made = FindMade(root);
    if (made == nullptr) {
        return Result<ObjectHandle>::Failure(ErrorCode::StaleHandle);
    }

    auto created =
        registry.NewObject<Object>(access, wrongType != TypeId{} ? wrongType : type, {}, {});
    if (!created) {
        return Result<ObjectHandle>::Failure(created.Error());
    }

    const ObjectHandle handle = created.Value().Handle();
    if (auto pushed = made->parts.TryPushBack(Move(created.Value())); !pushed) {
        return Result<ObjectHandle>::Failure(pushed.Error());
    }

    ++subobjectsMade;
    lastMade = handle;
    Tell(HostCall::SpawnSubobject, id);
    return Result<ObjectHandle>::Success(handle);
}

Result<void> RegistryHost::FinishSubobject(NetObjectId id, ObjectHandle root,
                                           ObjectHandle object) noexcept {
    ++subobjectsFinished;
    lastFinished = object;
    const Made* made = FindMade(root);
    CHECK((made != nullptr && made->finished && !object.IsNull()));
    const auto type = registry.AcquireType(access, object);
    const bool starts =
        unstartableType == TypeId{} || !type || type.Value().Id() != unstartableType;
    Tell(HostCall::FinishSubobject, id);
    if (finishSubobjectError != ErrorCode::None || !starts) {
        LosePart(root, object);
        return Result<void>::Failure(starts ? finishSubobjectError : ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

void RegistryHost::DestroySubobject(NetObjectId id, ObjectHandle root,
                                    ObjectHandle object) noexcept {
    ++subobjectsDestroyed;
    lastDropped = object;
    LosePart(root, object);
    Tell(HostCall::DestroySubobject, id);
}

void RegistryHost::LosePart(ObjectHandle root, ObjectHandle object) noexcept {
    Made* made = FindMade(root);
    for (usize part = 1; made != nullptr && part < made->parts.Size(); ++part) {
        if (made->parts[part].Handle() == object) {
            CHECK(made->parts.TryRemoveAt(part));
            CollectNow();
            return;
        }
    }

    CHECK(PhaseOf(root, object) == NetObjectPhase::Ending); // 게임이 먼저 없앴을 때만 없다
}

bool RegistryHost::LoseBasePart(ObjectHandle root, usize base) noexcept {
    const Made* made = FindMade(root);
    if (made == nullptr || base >= made->base.Size()) {
        return false;
    }

    LosePart(root, made->base[base]);
    return true;
}

void RegistryHost::DropKeptParts(ObjectHandle) noexcept {
    ++keptPartsDropped;
}

void RegistryHost::Detach(NetObjectId id, ObjectHandle root, bool keepsParts) noexcept {
    ++detached;
    detachedWithCalls += keepsParts ? 1 : 0;
    lastDetached = root;
    if (Made* made = FindMade(root); made != nullptr) {
        CHECK((made->finished && !made->detached &&
               made->id == (made->placed.level != 0 ? id : NetObjectId{})));
        made->detached = true;
        made->id = NetObjectId{};
    }

    Tell(HostCall::Detach, id);
}

ObjectHandle RegistryHost::MakePlaced(const NetPlacedObject& placed,
                                      Span<const TypeId> parts) noexcept {
    CHECK((placed.level != 0 && FindPlaced(placed).IsNull()));
    Made made(allocator_);
    for (const TypeId type : parts) {
        auto created = registry.NewObject<Object>(access, type, {}, {});
        CHECK(created);
        if (!created) {
            return ObjectHandle{};
        }

        CHECK(made.base.TryPushBack(created.Value().Handle()));
        CHECK(made.parts.TryPushBack(Move(created.Value())));
    }

    made.root = made.base[0];
    made.placed = placed;
    made.role = NetRole::Observing;
    made.finished = true;
    const ObjectHandle root = made.root;
    CHECK(made_.TryPushBack(Move(made)));
    return root;
}

void RegistryHost::DropLevel(uint32 level) noexcept {
    for (usize index = made_.Size(); index != 0; --index) {
        const Made& made = made_[index - 1];
        if (made.placed.level == level) {
            CHECK(made.id.IsNull()); // 번호를 먼저 푼다
            CHECK(made_.TryRemoveAtSwap(index - 1));
        }
    }

    CollectNow();
}

bool RegistryHost::IsBound(ObjectHandle root) const noexcept {
    const Made* made = FindMade(root);
    return made != nullptr && !made->id.IsNull();
}

// 명단의 구성원이면 entity는 시험이 정한 것이고 요청에는 없다.
ObjectHandle RegistryHost::FindPlaced(const NetPlacedObject& placed) const noexcept {
    for (const Made& made : made_) {
        if (made.placed.level == placed.level && placed.level != 0 &&
            (placed.member != NetPlacedObject::NotInRoster ? made.placed.member == placed.member
                                                           : made.placed.entity == placed.entity)) {
            return made.root;
        }
    }

    return ObjectHandle{};
}

Result<void> RegistryHost::Bind(NetObjectId id, const NetPlacedObject& placed, uint64 partsHash,
                                Span<ObjectHandle> parts) noexcept {
    if (bindError != ErrorCode::None) {
        return Result<void>::Failure(bindError);
    }

    Made* made = FindMade(FindPlaced(placed));
    if (made == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!made->id.IsNull()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (made->base.Size() != parts.Size()) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    for (usize part = 0; part < parts.Size(); ++part) {
        bool lives = false;
        for (const RootRef<Object>& held : made->parts) {
            lives = lives || held.Handle() == made->base[part];
        }

        parts[part] = lives ? made->base[part] : ObjectHandle{};
    }

    made->id = id;
    made->detached = false;
    made->role = NetRole::Observing;
    made->owned = false;
    lastPartsHash = partsHash;
    boundAsSaved |= placed.asSaved && bound < 64 ? uint64{1} << bound : 0;
    ++bound;
    Tell(HostCall::Bind, id);
    return Result<void>::Success();
}

void RegistryHost::Unbind(NetObjectId id, ObjectHandle root) noexcept {
    ++unbound;
    if (Made* made = FindMade(root); made != nullptr) {
        CHECK((made->id == id && !made->detached));
        made->id = NetObjectId{};
    }

    Tell(HostCall::Unbind, id);
}

bool RegistryHost::IsDetached(ObjectHandle object) const noexcept {
    for (const Made& made : made_) {
        for (const RootRef<Object>& part : made.parts) {
            if (made.detached && part.Handle() == object) {
                return true;
            }
        }
    }

    return false;
}

void RegistryHost::SetRole(NetObjectId id, ObjectHandle root, NetRole role, bool owned) noexcept {
    ++rolesStored;
    if (Made* made = FindMade(root); made != nullptr) {
        CHECK((made->role != role || made->owned != owned));
        made->role = role;
        made->owned = owned;
    }

    Tell(HostCall::SetRole, id);
}

void RegistryHost::OnRoleChanged(NetObjectId id, ObjectHandle root, NetRole role,
                                 bool owned) noexcept {
    ++roleChanges;
    const Made* made = FindMade(root);
    CHECK((made != nullptr && made->finished && made->role == role && made->owned == owned));
    Tell(HostCall::RoleChanged, id);
}

NetObjectPhase RegistryHost::PhaseOf(ObjectHandle root, ObjectHandle part) const noexcept {
    const auto lives = [&](ObjectHandle object) noexcept {
        const auto state = registry.InspectLifecycle(access, object);
        return state && state.Value() == ObjectLifecycle::Alive;
    };
    const Made* made = FindMade(root);
    if (made == nullptr || !lives(root)) {
        return NetObjectPhase::Ending;
    }

    for (const RootRef<Object>& held : made->parts) {
        if (held.Handle() == part && lives(part)) {
            return playing ? NetObjectPhase::Playing : NetObjectPhase::BeforePlay;
        }
    }

    return NetObjectPhase::Ending;
}

// 부르는 쪽은 배치 부분이 있는, 살아 있는 객체만 묻는다. UseFinalPlace만 끝내기 앞에도 온다.
NetPlacementAnswer RegistryHost::PlacementOf(NetObjectId id, ObjectHandle root) const noexcept {
    CHECK((placement != nullptr && PhaseOf(root, root) != NetObjectPhase::Ending));
    return placement != nullptr ? placement->PlacementOf(id) : NetPlacementAnswer{};
}

bool RegistryHost::Place(NetObjectId id, ObjectHandle root) noexcept {
    const Made* made = FindMade(root);
    CHECK((placement != nullptr && made != nullptr && made->finished && !made->detached));
    return placement == nullptr || placement->Place(id);
}

bool RegistryHost::Hold(NetObjectId id, ObjectHandle root) noexcept {
    const Made* made = FindMade(root);
    CHECK((placement != nullptr && made != nullptr && made->finished && !made->detached));
    return placement != nullptr && placement->Hold(id);
}

bool RegistryHost::UseFinalPlace(NetObjectId id, ObjectHandle root) noexcept {
    const Made* made = FindMade(root);
    CHECK((placement != nullptr && made != nullptr && !made->detached));
    return placement != nullptr && placement->UseFinalPlace(id);
}

// 끝낸 객체의, 살아 있는 부분만 온다.
NetPartsPlaced RegistryHost::PlaceParts(NetObjectId id, ObjectHandle root,
                                        const NetFieldMask& parts) noexcept {
    const Made* made = FindMade(root);
    CHECK((placement != nullptr && made != nullptr && made->finished && !made->detached));
    CHECK(!parts.IsEmpty());
    return placement != nullptr ? placement->PlaceParts(id, parts) : NetPartsPlaced{.done = parts};
}

bool RegistryHost::HasPlace(ObjectHandle object) const noexcept {
    CHECK((placement != nullptr && !object.IsNull()));
    return placement != nullptr && placement->HasPlace(object);
}

NetPlacementAnswer RegistryHost::PartPlacementOf(NetObjectId id, ObjectHandle root,
                                                 ObjectHandle object) const noexcept {
    // 루트를 끝내기 앞에도 묻는다.
    const Made* made = FindMade(root);
    CHECK((placement != nullptr && made != nullptr && !made->detached));
    CHECK(!object.IsNull());
    return placement != nullptr ? placement->PartPlacementOf(id, object) : NetPlacementAnswer{};
}

bool RegistryHost::HoldParts(NetObjectId id, ObjectHandle root,
                             const NetFieldMask& parts) noexcept {
    const Made* made = FindMade(root);
    CHECK((placement != nullptr && made != nullptr && made->finished && !made->detached));
    CHECK(!parts.IsEmpty());
    return placement != nullptr && placement->HoldParts(id, parts);
}

bool RegistryHost::Knows(ObjectHandle root, NetRole role, bool owned, usize parts) const noexcept {
    for (const Made& made : made_) {
        if (made.root == root) {
            return made.finished && !made.detached && made.role == role && made.owned == owned &&
                   made.parts.Size() == parts;
        }
    }

    return false;
}

void RegistryHost::Destroy(NetObjectId id, ObjectHandle root, NetDestroyReason reason) noexcept {
    ++destroyed;
    lastReason = reason;
    Lose(root);
    Tell(HostCall::Destroy, id);
}

// 받는 쪽 메모리가 모자라거나 통지 중이라 객체를 빌리고 있으면 다음 회수까지 남는다.
void RegistryHost::CollectNow() noexcept {
    const auto collected = registry.Collect(access);
    CHECK((collected || collected.Error() == ErrorCode::OutOfMemory ||
           collected.Error() == ErrorCode::Busy));
}

void RegistryHost::Lose(ObjectHandle root) noexcept {
    for (usize index = 0; index < made_.Size(); ++index) {
        if (made_[index].root == root) {
            CHECK(made_.TryRemoveAtSwap(index));
            CollectNow();
            return;
        }
    }
}

ServerSide::ServerSide(ReplicationTypes& types, const NetServerReplicationDesc& desc) noexcept
    : references(&types.names),
      registry(types.allocator, types.types, {0x4e525356, 1}, NamedBy(types.names)),
      access(registry.OwnerAccess()), replication(registry, access, types.schemas, types.table) {
    REQUIRE(stats.TryInitialize(NetStatScope::Host));
    context.references = &references;
    context.stats = &stats;
    REQUIRE(replication.TryInitialize(desc));
    auto made = TryMakeNetCaptureNames(types.table);
    REQUIRE(made);
    captureNames = Move(made.Value());
    REQUIRE(schemaNames.TryRead(captureNames->Content()));
}

void ServerSide::Pass(bool mayFail) noexcept {
    const auto passed = replication.BeginPass(++tick, context, judges);
    CHECK((passed || (mayFail && passed.Error() == ErrorCode::OutOfMemory)));
    Judge();
}

void ServerSide::Judge() noexcept {
    nowMs += tickMs;
    watched.Update(static_cast<uint64>(nowMs * 1.0e6));
    replication.JudgePass(
        {.nowMs = static_cast<uint64>(nowMs), .tickMs = tickMs, .watched = watched.Now()}, judges);
}

void ServerSide::Mark(ObjectHandle object, StringView field) noexcept {
    CHECK(registry.MarkNetDirty(access, object, FieldId(object, field)));
}

Guid ServerSide::FieldId(ObjectHandle object, StringView field) noexcept {
    auto lease = registry.AcquireType(access, object);
    CHECK(lease);
    for (usize index = 0; lease && index < lease.Value().Schema().fields.Size(); ++index) {
        const FieldSchema& candidate = lease.Value().Schema().fields[index];
        if (StringView(candidate.name.Data(), candidate.name.Size()) == field) {
            return candidate.id;
        }
    }

    CHECK(false);
    return Guid{};
}

ClientSide::ClientSide(ReplicationTypes& types, const NetClientReplicationDesc& desc,
                       Allocator* objects, NamePool* names) noexcept
    : references(names != nullptr ? names : &types.names),
      registry(objects != nullptr ? *objects : types.allocator, types.types, {0x4e52434c, 1},
               NamedBy(names != nullptr ? *names : types.names)),
      host(registry, types.allocator), replication(registry, host.access, host, types.table, desc) {
    REQUIRE(stats.TryInitialize(NetStatScope::Host));
    context.references = &references;
    context.stats = &stats;
}

namespace {

void KeepNotes(TestPacket& packet, const NetPacketNotes& notes) noexcept {
    NetPacketNoteReader reader(notes.View());
    uint32 offset = 0;
    Span<const uint8> note;
    packet.noteBytes = 0;
    packet.isNoteCut = notes.IsCut();
    if (reader.Next(offset, note)) {
        REQUIRE(note.Size() <= sizeof(packet.notes));
        packet.noteBytes = note.Size();
        platform::MemoryCopy(packet.notes, note.Data(), note.Size());
    }
}

// write(writer)가 State frame을 쓰고 남은 것이 있는지 답한다.
template <class Write>
void FillPacket(const ServerSide& server, TestPacket& packet, usize capacity, usize ledgerItems,
                Write&& write) noexcept {
    NetPacketWriter writer(Span<uint8>(packet.body, capacity), ledgerItems);
    NetPacketNotes notes;
    writer.SetNotes(server.takesNotes ? &notes : nullptr);
    writer.BeginFrame(NetFrameKind::Ping).WriteBits(0, 64);
    CHECK(writer.EndFrame() && writer.Body().Size() == TestLeadingBytes);
    packet.more = write(writer);
    packet.bytes = writer.FrameCount() == 1 ? 0 : writer.Body().Size();
    packet.itemCount = 0;
    for (const NetPacketItem& item : writer.Items()) {
        packet.items[packet.itemCount++] = item;
    }

    CHECK((server.takesNotes || (!notes.IsCut() && notes.View().IsEmpty())));
    KeepNotes(packet, notes);
    if (server.takesNotes && !notes.IsCut()) {
        CheckPacketNotes(server.replication.Table(), server.schemaNames, writer.Body(), notes);
    }
}

} // namespace

void WritePacket(ServerSide& server, uint32 connection, TestPacket& packet, usize capacity,
                 usize ledgerItems) noexcept {
    FillPacket(server, packet, capacity, ledgerItems, [&](NetPacketWriter& writer) noexcept {
        return server.replication.WriteState(connection, writer, server.context);
    });
}

bool WriteControlled(ServerSide& server, uint32 connection, TestPacket& packet, usize capacity,
                     usize reservedBytes) noexcept {
    CHECK(server.replication.TryReserveWriters(1));
    bool isComplete = false;
    FillPacket(server, packet, capacity, TestLedgerItems, [&](NetPacketWriter& writer) noexcept {
        isComplete = server.replication.WriteControlledAs(0, connection, writer, server.context,
                                                          reservedBytes);
        return false;
    });
    server.replication.FinishWrites(&server.stats);
    return isComplete;
}

void WritePacketAs(ServerSide& server, uint32 worker, uint32 connection, TestPacket& packet,
                   usize capacity) noexcept {
    FillPacket(server, packet, capacity, TestLedgerItems, [&](NetPacketWriter& writer) noexcept {
        return server.replication.WriteStateAs(worker, connection, writer, server.context);
    });
}

ErrorCode ReadPacket(ClientSide& client, Span<const uint8> body) noexcept {
    NetFrameReader frames(body);
    NetFrameView frame;
    while (frames.Next(frame)) {
        if (frame.kind != NetFrameKind::State) {
            continue;
        }

        NetBitReader reader(frame.content);
        if (auto read = client.replication.ReadState(reader, client.context); !read) {
            return read.Error();
        }
    }

    return frames.HasFailed() ? ErrorCode::CorruptData : ErrorCode::None;
}

void Resolve(ServerSide& server, uint32 connection, const TestPacket& packet,
             bool delivered) noexcept {
    NetPacketFate fate;
    fate.number = packet.number;
    fate.delivered = delivered;
    fate.eliciting = true;
    fate.items = Span<const NetPacketItem>(packet.items, packet.itemCount);
    server.replication.OnPacketFate(connection, fate);
}

Result<uint32> TestMessages::TrySendMessage(Span<const uint8> message,
                                            const NetMessageOptions& options) noexcept {
    ++attempts;
    if (failure != ErrorCode::None) {
        return Result<uint32>::Failure(failure);
    }

    Message copy(allocator_);
    CHECK(copy.bytes.TryAppend(message));
    CHECK(copy.notes.TryAppend(options.note));
    CHECK(copy.notes.TryAppend(options.firstNote));
    copy.isNoteCut = options.isNoteCut;
    if (schemas == nullptr) {
        CHECK((options.note.IsEmpty() && options.firstNote.IsEmpty() && !options.isNoteCut));
    } else if (!options.isNoteCut) {
        CheckMessageNotes(schemas->replication.Table(), schemas->schemaNames, message, options);
    }

    // 다른 계층의 메시지가 섞이므로 순번은 이어지지 않는다.
    next_ += 3;
    copy.sequence = next_;
    CHECK(queue_.TryPushBack(Move(copy)));
    return Result<uint32>::Success(next_);
}

bool TestMessages::DeliverNext(ServerSide& server, ClientSide& client, uint32 connection) noexcept {
    if (queue_.IsEmpty()) {
        return false;
    }

    auto read = client.replication.ReadMessage(Front(), client.context);
    error = read ? ErrorCode::None : read.Error();
    if (!read) {
        return false;
    }

    server.replication.OnMessageDelivered(connection, FrontSequence());
    Pop();
    return true;
}

uint32 Deliver(ServerSide& server, ClientSide& client, uint32 connection, usize capacity) noexcept {
    uint32 count = 0;
    TestMessages messages(server.registry.ObjectAllocator());
    messages.schemas = server.takesNotes ? &server : nullptr;
    TestPacket packet;
    do {
        do {
            WritePacket(server, connection, packet, capacity);
            if (packet.bytes == 0) {
                break;
            }

            CHECK(ReadPacket(client, packet.Body()) == ErrorCode::None);
            Resolve(server, connection, packet, true);
            ++count;
        } while (packet.more && count < 10'000);

        (void)server.replication.SendLargeRecords(connection, messages, server.context);
        packet.more = messages.Count() != 0;
        while (messages.DeliverNext(server, client, connection)) {
        }

        CHECK(messages.Count() == 0);
    } while (packet.more && count < 10'000);

    return count;
}

namespace {

// 받는 쪽은 받은 정밀도로만 안다. 그 정밀도로 쓴 bit가 같아야 한다.
bool IsSameFor(const NetSchema& schema, usize field, Span<const uint8> mine,
               Span<const uint8> theirs, NetAudience audience,
               const NetValueContext& context) noexcept {
    if (!schema.Fields()[field].predicted || audience == NetAudience::Controller) {
        return schema.IsSame(field, mine, theirs);
    }

    uint8 left[64]{};
    uint8 right[64]{};
    NetBitWriter leftWriter(left);
    NetBitWriter rightWriter(right);
    schema.Write(field, mine, leftWriter, audience, context);
    schema.Write(field, theirs, rightWriter, audience, context);
    CHECK((!leftWriter.HasOverflowed() && !rightWriter.HasOverflowed()));
    bool same = leftWriter.BitPosition() == rightWriter.BitPosition();
    for (usize byte = 0; byte < sizeof(left); ++byte) {
        same = same && left[byte] == right[byte];
    }

    return same;
}

bool HasPartConverged(ServerSide& server, ClientSide& client, NetStateRef mine, NetStateRef theirs,
                      const NetFieldMask& visible, NetAudience audience) noexcept {
    const NetTypeSchema& type = *server.replication.Store().Type(mine);
    const NetSchema& schema = type.Schema();
    auto borrow = client.registry.Resolve<Object>(client.host.access,
                                                  client.replication.Store().Object(theirs));
    if (!borrow) {
        return false;
    }

    const Object& object = *borrow.Value().Get().Value();
    bool same = true;
    for (usize field = 0; field < schema.Fields().Size(); ++field) {
        if (!visible.Test(field)) {
            continue;
        }

        same =
            same && IsSameFor(schema, field, server.replication.Store().State(mine),
                              client.replication.Store().State(theirs), audience, server.context);
        if (schema.FieldNode(field).hasObjects) {
            continue; // 이쪽에 없는 대상은 객체에 null로 있다. NetReferenceTests가 따로 본다
        }

        // 객체에 쓴 값도 다시 양자화하면 같다.
        auto matches = schema.Matches(field, type.Value(object, field),
                                      client.replication.Store().State(theirs), client.context);
        same = same && matches && matches.Value();
    }

    return same;
}

} // namespace

bool HasConverged(ServerSide& server, ClientSide& client, uint32 connection,
                  Span<const NetObjectId> objects, Span<const TestScope> scopes) noexcept {
    const NetGroupSet& groups = server.replication.Groups();
    uint32 expected = 0;
    for (usize index = 0; index < objects.Size(); ++index) {
        const NetObjectId id = objects[index];
        const TestScope scope = scopes.IsEmpty() ? TestScope{} : scopes[index];
        const bool owner = server.replication.OwnerOf(id) == connection;
        const bool controller = server.replication.ControllerOf(id) == connection;
        const bool inScope = (!scope.ownerOnly || owner) &&
                             (scope.group.IsNull() || groups.IsMember(scope.group, connection));
        const NetRecordState state = server.replication.RecordState(connection, id);
        if (!inScope) {
            if (state != NetRecordState::None && !(scope.keep && state == NetRecordState::Paused)) {
                return false;
            }

            // 생성이 사라진 채 멈췄으면 받는 쪽에는 없다. 다시 들어오면 생성부터 보낸다.
            expected += state == NetRecordState::Paused && client.replication.PartCount(id) != 0;
            continue;
        }

        ++expected;
        const Span<const NetObjectPart> parts = server.replication.Parts(id);
        if (state != NetRecordState::Present || client.replication.PartCount(id) != parts.Size()) {
            return false;
        }

        const Optional<uint8> stream = client.replication.StreamOf(id);
        if (server.replication.TouchOf(id) == NetTouch::None) {
            // 저장된 그대로다. 아무것도 오지 않아야 한다.
            if (stream) {
                return false;
            }

            for (usize part = 0; part < parts.Size(); ++part) {
                const NetStateRef theirs = client.replication.StateOf(id, part);
                for (const uint32 revision : client.replication.Store().FieldRevisions(theirs)) {
                    if (revision != 0) {
                        return false;
                    }
                }
            }

            continue;
        }

        if (!stream || *stream != server.replication.RpcPeerOf(connection, id).stream) {
            return false;
        }

        usize live = 0;
        for (usize part = 0; part < parts.Size(); ++part) {
            const NetStateRef theirs = client.replication.StateOf(id, part);
            if (parts[part].object.IsNull() != !theirs.IsValid()) {
                return false;
            }

            if (parts[part].object.IsNull()) {
                continue;
            }

            ++live;
            const NetStateRef mine = server.replication.Capture().Find(parts[part].object);
            if (!mine.IsValid() || server.replication.Store().Type(mine)->Type().Id() !=
                                       client.replication.Store().Type(theirs)->Type().Id()) {
                return false;
            }

            const NetSchema& schema = server.replication.Store().Type(mine)->Schema();
            NetFieldMask visible = owner ? schema.OwnerFields() : schema.OtherFields();
            for (usize field = 0; field < schema.Fields().Size(); ++field) {
                const NetSchemaField& entry = schema.Fields()[field];
                if ((entry.group != NetSchemaField::NoGroup &&
                     !groups.IsMember(scope.allies, connection)) ||
                    (part == 0 && entry.name == scope.closed)) {
                    visible.Clear(field);
                }
            }

            if (!HasPartConverged(server, client, mine, theirs, visible,
                                  controller ? NetAudience::Controller : NetAudience::Observer)) {
                return false;
            }
        }

        const NetRole role = controller ? NetRole::Controlling : NetRole::Observing;
        if (client.replication.RoleOf(id) != role || client.replication.IsOwned(id) != owner ||
            !client.host.Knows(client.replication.Find(id), role, owner, live)) {
            return false;
        }
    }

    return client.replication.ObjectCount() == expected;
}

bool IsDumpReceived(ServerSide& server, const ClientSide& client, uint32 connection) noexcept {
    SystemAllocator system;
    StringBuilder<4096> sent(system);
    StringBuilder<4096> received(system);
    if (!server.replication.DescribeState(connection, connection, sent) ||
        !client.replication.DescribeState(received)) {
        return false;
    }

    constexpr StringView Hidden = "(initial only)";
    StringView mine = sent.View();
    StringView theirs = received.View();
    StringView wanted;
    StringView line;
    // 머리는 서로 다르다.
    for (uint32 at = 0; at < 3; ++at) {
        if (!mine.Split("\n", wanted, mine) || !theirs.Split("\n", line, theirs)) {
            return false;
        }
    }

    while (mine.Split("\n", wanted, mine)) {
        // 한 번만 보내는 필드의 값은 서버 쪽만 가릴 수 있다.
        const bool hidden = wanted.EndsWith(Hidden, StringComparison::CaseSensitive);
        const StringView start =
            hidden ? wanted.SliceBytes(0, wanted.ByteCount() - Hidden.ByteCount()) : wanted;
        bool found = false;
        while (!found && theirs.Split("\n", line, theirs)) {
            found =
                hidden ? line.StartsWith(start, StringComparison::CaseSensitive) : line == wanted;
        }

        if (!found) {
            Log::Error(LogCategory{"NetTest"}, "The client does not have this line: {Line}",
                       wanted);
            return false;
        }
    }

    return true;
}

} // namespace rocks::net::test
