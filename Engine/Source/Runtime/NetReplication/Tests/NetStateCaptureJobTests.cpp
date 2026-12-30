#include "NetReplicationTestSupport.h"
#include "NetValueTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Optional.h>
#include <Core/Text/StringBuilder.h>
#include <NetBase/NetJobRunner.h>
#include <NetBase/Tests/NetJobWorkers.h>
#include <NetReplication/NetStateCapture.h>
#include <Platform/Process.h>
#include <TestSupport/HostFailure.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/ProcessProbe.h>
#include <string.h>

// 양자화를 작업으로 나눈 것의 시험이다(Docs/Design/GameNetworking 7.37절). 나눈 채로 전체가 맞게
// 도는지는 NetServerWholeRandomTests.cpp가 본다.
namespace rocks::test {
bool RegisterProcessProbe(const char* mode,
                          int (*function)(int, const char* const*) noexcept) noexcept;
} // namespace rocks::test

namespace rocks::net::test {
namespace net_state_capture_job_tests_file {

using namespace reflection_fixture;
using rocks::test::NFailAllocator;

constexpr uint32 JobObjects = 64;
constexpr uint32 BatchObjects = 64 * JobObjects;

// 가리키는 것을 물을 때 시험이 끼어든다.
class HookedReferences final : public NetReferenceCodec {
public:
    Result<NetObjectReference> FindObject(ObjectHandle object, bool allowPlaced) noexcept override {
        if (onFind != nullptr) {
            onFind(user);
        }

        return plain.FindObject(object, allowPlaced);
    }

    Result<ObjectHandle> ObjectOf(const NetObjectReference& reference,
                                  TypeId type) noexcept override {
        return plain.ObjectOf(reference, type);
    }

    bool HasObject(const NetObjectReference& reference) noexcept override {
        return plain.HasObject(reference);
    }

    void WriteObject(NetBitWriter& writer, const NetObjectReference& reference) noexcept override {
        plain.WriteObject(writer, reference);
    }

    Result<NetObjectReference> ReadObject(NetBitReader& reader) noexcept override {
        return plain.ReadObject(reader);
    }

    NetPlacedName PlacedNameOf(const NetObjectReference& reference) noexcept override {
        return plain.PlacedNameOf(reference);
    }

    Result<void> CheckName(Name name) noexcept override {
        return plain.CheckName(name);
    }

    void WriteName(NetBitWriter& writer, Name name) noexcept override {
        plain.WriteName(writer, name);
    }

    Result<Name> ReadName(NetBitReader& reader) noexcept override {
        return plain.ReadName(reader);
    }

    void WriteAsset(NetBitWriter& writer, AssetId asset) noexcept override {
        plain.WriteAsset(writer, asset);
    }

    Result<AssetId> ReadAsset(NetBitReader& reader) noexcept override {
        return plain.ReadAsset(reader);
    }

    void WriteClass(NetBitWriter& writer, TypeId type) noexcept override {
        plain.WriteClass(writer, type);
    }

    Result<TypeId> ReadClass(NetBitReader& reader) noexcept override {
        return plain.ReadClass(reader);
    }

    Result<void> CheckClass(TypeId type, TypeId base) noexcept override {
        return plain.CheckClass(type, base);
    }

    NameLease TextOf(Name name) noexcept override {
        return plain.TextOf(name);
    }

    PlainReferences plain;
    void (*onFind)(void* user) noexcept = nullptr;
    void* user = nullptr;
};

RegistryOptions NamedBy(NamePool& names) noexcept {
    RegistryOptions options;
    options.names = &names;
    return options;
}

// 권한 쪽의 등록부, 저장소, 양자화다. schema의 표는 저마다라 처음 알린 것도 저마다 센다.
struct Rig {
    explicit Rig(ReplicationTypes& from) noexcept
        : types(from), registry(from.allocator, from.types, {0x4e534a42, 1}, NamedBy(from.names)) {
        REQUIRE(stats.TryInitialize(NetStatScope::Host));
        REQUIRE(capture.TryAttach());
    }

    template <class T>
    RootRef<T> Make() noexcept {
        auto created = registry.NewObject<T>(access, TypeIdOf<T>(), {}, {});
        CHECK(created);
        return created ? Move(created.Value()) : RootRef<T>();
    }

    template <class T>
    T& Get(const RootRef<T>& root) noexcept {
        auto borrow = registry.Resolve<T>(access, root.Handle());
        CHECK(borrow);
        return *borrow.Value().Get().Value();
    }

    NetStateRef Add(ObjectHandle object) noexcept {
        auto added = capture.Add(object, NetStateOrigin::Spawned, context);
        CHECK(added);
        return added ? added.Value() : NetStateRef{};
    }

    usize FieldOf(NetStateRef ref, StringView name) noexcept {
        const Span<const NetSchemaField> fields = store.Type(ref)->Schema().Fields();
        for (usize index = 0; index < fields.Size(); ++index) {
            if (fields[index].name == name) {
                return index;
            }
        }

        CHECK(false);
        return 0;
    }

    ReplicationTypes& types;
    HookedReferences references;
    ObjectRegistry registry;
    ObjectAccessContext access = registry.OwnerAccess();
    NetSchemaCache schemas;
    NetStateStore store;
    NetStatBlock stats;
    NetValueContext context{.references = &references, .stats = &stats};
    NetStateCapture capture{registry, access, schemas, store};
};

bool IsPlain(const NetSchema& schema, StringView name, StringView field) noexcept {
    for (usize index = 0; index < schema.Fields().Size(); ++index) {
        if (schema.Fields()[index].name == field) {
            return index < 64 && (schema.PlainFields() >> index & 1) != 0;
        }
    }

    printf("  no field %.*s in %.*s\n", static_cast<int>(field.ByteCount()), field.Data(),
           static_cast<int>(name.ByteCount()), name.Data());
    CHECK(false);
    return false;
}

// 무엇을 worker가 양자화해도 되는지는 허용 목록이다. 표를 고치거나 할당하는 것은 하나도 들지
// 않는다.
TEST(NetSchema_PlainFieldsAreOnAList) {
    ReplicationTypes types;
    Rig rig(types);
    auto model = rig.Make<ReplicatedModel>();
    const NetSchema& fields = rig.store.Type(rig.Add(model.Handle()))->Schema();
    for (const StringView name :
         {StringView("health"), StringView("ammo"), StringView("team"), StringView("alertness"),
          StringView("stance"), StringView("velocity"), StringView("aim"), StringView("facing"),
          StringView("look"), StringView("placement"), StringView("marker"), StringView("slots")}) {
        CHECK(IsPlain(fields, "ReplicatedModel", name));
    }

    for (const StringView name : {StringView("title"), StringView("scores"), StringView("tags"),
                                  StringView("names"), StringView("lastHit"), StringView("hits"),
                                  StringView("caption"), StringView("partner")}) {
        CHECK(!IsPlain(fields, "ReplicatedModel", name));
    }

    auto references = rig.Make<ReplicatedReferences>();
    const NetSchema& names = rig.store.Type(rig.Add(references.Handle()))->Schema();
    CHECK(IsPlain(names, "ReplicatedReferences", "count"));
    for (const StringView name :
         {StringView("target"), StringView("members"), StringView("named"), StringView("title"),
          StringView("tags"), StringView("history"), StringView("icon"), StringView("kind")}) {
        CHECK(!IsPlain(names, "ReplicatedReferences", name));
    }

    auto links = rig.Make<ReplicatedLinks>();
    CHECK(rig.store.Type(rig.Add(links.Handle()))->Schema().PlainFields() == 0);
    auto inventory = rig.Make<ReplicatedInventory>();
    const NetSchema& items = rig.store.Type(rig.Add(inventory.Handle()))->Schema();
    CHECK(items.PlainFields() == uint64{1} << 5); // coins만이다
}

struct Named {
    int32 first = 0;
    Name name;
};

// 깊이 든 것, 크기의 경계, 번호의 경계다.
TEST(NetSchema_PlainFieldsHaveLimits) {
    const auto plainOf = [](const NetValueShape& shape) noexcept {
        FieldRig rig(shape);
        CHECK(rig.schema);
        return rig.schema && rig.schema->PlainFields() == 1;
    };
    const auto array = [](const NetValueShape& child, const RuntimeContainerOps* ops,
                          uint32 count) noexcept {
        return NetValueShape{.id = {2, 0},
                             .name = "items",
                             .kind = ValueKind::StaticArray,
                             .container = ops,
                             .elementCount = count,
                             .children = Span<const NetValueShape>(&child, 1)};
    };
    const NetValueShape byte{.kind = ValueKind::UInt8};
    CHECK(plainOf(array(byte, rocks::detail::ContainerOpsOf<uint8[256]>(), 256)));
    CHECK(!plainOf(array(byte, rocks::detail::ContainerOpsOf<uint8[257]>(), 257)));

    const NetValueShape members[] = {{.id = {10, 1},
                                      .name = "first",
                                      .kind = ValueKind::Int32,
                                      .address = &MemberAddress<&Named::first>},
                                     {.id = {10, 2},
                                      .name = "name",
                                      .kind = ValueKind::Name,
                                      .address = &MemberAddress<&Named::name>}};
    const auto structure = [&](usize count) noexcept {
        return NetValueShape{.id = {1, 0},
                             .name = "item",
                             .kind = ValueKind::Struct,
                             .type = {20, 1},
                             .children = Span<const NetValueShape>(members, count)};
    };
    CHECK((plainOf(structure(1)) && !plainOf(structure(2))));
    const NetValueShape named = structure(2);
    CHECK(!plainOf(array(named, rocks::detail::ContainerOpsOf<Named[2]>(), 2)));
    const NetValueShape optional{.id = {2, 0},
                                 .name = "maybe",
                                 .kind = ValueKind::Optional,
                                 .container = rocks::detail::ContainerOpsOf<Optional<Named>>(),
                                 .children = Span<const NetValueShape>(&named, 1)};
    CHECK(!plainOf(optional));

    // 앞의 64개까지만 표시한다.
    NetValueShape many[66];
    for (uint32 index = 0; index < 66; ++index) {
        many[index] = {.id = {3, index + 1}, .name = "number", .kind = ValueKind::Int32};
    }

    const auto made = NetSchema::TryMake(
        {.type = Guid{1, 1}, .name = "Many", .fields = Span<const NetValueShape>(many, 66)});
    REQUIRE(made);
    CHECK(made.Value()->PlainFields() == ~uint64{0});
}

// 두 함수는 같은 상태를 만든다. 다른 것은 잘림을 알리는지뿐이다.
TEST(NetSchema_PlainQuantizingGivesTheSameState) {
    const FieldNetMeta meta{
        .hasRange = true, .integerMinimum = static_cast<uint64>(int64{-5}), .integerSpan = 10};
    const NetValueShape shape{
        .id = {1, 1}, .name = "score", .kind = ValueKind::Int32, .net = &meta};
    FieldRig rig(shape);
    REQUIRE(rig.schema);
    REQUIRE(TryRegisterNetReplicationStats());
    NetStatBlock stats;
    REQUIRE(stats.TryInitialize(NetStatScope::Host));
    rig.context.stats = &stats;
    uint64 clampedCount = 0;
    for (const int32 value : {0, 3, 3, 9, 9, 7, -5, -100, 0}) {
        const auto usual = rig.schema->Quantize(0, &value, rig.Server(), rig.context);
        REQUIRE(usual);
        bool clamped = false;
        const bool changed = rig.schema->QuantizePlain(0, &value, rig.Client(), clamped);
        CHECK(changed == usual.Value());
        CHECK(clamped == (value > 5 || value < -5));
        CHECK(rig.schema->IsSame(0, rig.Server(), rig.Client()));
        clampedCount += clamped ? 1 : 0;
        CHECK(rig.schema->ClampedCount(0) == clampedCount); // 부른 쪽이 알릴 때까지 세지 않는다
    }

    rig.schema->NoteClamped(0, rig.context);
    CHECK(rig.schema->ClampedCount(0) == clampedCount + 1);
    CHECK(stats.Total(StatQuantizeClamped) == clampedCount + 1);
}

// 묶음은 객체 4,096개다. 바로 앞뒤와, 묶음의 처음과 끝과 작업 하나 전부가 없어진 것을 본다.
TEST(NetStateCapture_BatchesMeetAtTheirEdges) {
    ReplicationTypes types;
    NetJobWorkers workers(3);
    for (const uint32 count : {BatchObjects - 1, BatchObjects, BatchObjects + 1}) {
        Rig rig(types);
        NetJobRunner jobs;
        jobs.SetWorkers(&workers.scheduler);
        Array<RootRef<ReplicatedWriter>> roots(types.allocator);
        Array<NetStateRef> refs(types.allocator);
        for (uint32 index = 0; index < count; ++index) {
            REQUIRE(roots.TryPushBack(rig.Make<ReplicatedWriter>()));
            rig.Get(roots[index]).speed = static_cast<int32>(index);
            REQUIRE(refs.TryPushBack(rig.Add(roots[index].Handle())));
        }

        auto first = rig.capture.Capture(1, rig.context, &jobs);
        REQUIRE(first);
        CHECK((first.Value().objects == count && rig.capture.Changed().Size() == count));
        CHECK(first.Value().jobs == (count + JobObjects - 1) / JobObjects);
        CHECK(first.Value().batches == (count > BatchObjects ? 2u : 1u));
        CHECK((first.Value().work.workers >= 1 && first.Value().work.workNs != 0));

        // 두 번째 패스에는 하나 걸러 바뀐다. 없어진 것은 마지막 값으로 남고, 새것은 값을 담기 전에
        // 없어져 빠진다.
        const auto isGone = [&](uint32 index) noexcept {
            return index == 0 || index == count - 1 || (index >= 128 && index < 256);
        };
        for (uint32 index = 0; index < count; ++index) {
            REQUIRE(rig.Get(roots[index]).SetSpeed(static_cast<int32>(index) + (index % 2)));
            REQUIRE(rig.Get(roots[index]).SetGold(1));
            if (isGone(index)) {
                REQUIRE(rig.registry.RequestDestroy(rig.access, roots[index].Handle()));
            }
        }

        auto lost = rig.Make<ReplicatedWriter>();
        (void)rig.Add(lost.Handle());
        REQUIRE(rig.registry.RequestDestroy(rig.access, lost.Handle()));
        auto second = rig.capture.Capture(2, rig.context, &jobs);
        REQUIRE(second);
        CHECK((second.Value().objects == count - 130 && second.Value().deferred == 0));
        CHECK((rig.capture.LostCount() == 1 && rig.store.DirtyCount() == 0));
        const usize speed = rig.FieldOf(refs[0], "speed");
        const usize gold = rig.FieldOf(refs[0], "gold");
        uint32 wrong = 0;
        for (uint32 index = 0; index < count; ++index) {
            const Span<const uint32> revisions = rig.store.FieldRevisions(refs[index]);
            const bool isKept = !isGone(index);
            wrong += revisions[gold] != (isKept ? 2u : 1u);
            wrong += revisions[speed] != (isKept && index % 2 == 1 ? 2u : 1u);
        }

        CHECK(wrong == 0);
        CHECK(rig.stats.Total(StatReplDirtyObjects) == uint64{count} + count - 130);
    }
}

// 평범하지 않은 필드만 있는 객체도, 아무것도 가리키지 않는 것도 순번을 받고 목록에 든다.
TEST(NetStateCapture_ObjectsWithoutPlainFieldsAreNotSkipped) {
    ReplicationTypes types;
    Rig rig(types);
    rig.capture.LimitBatches(1, 1);
    auto links = rig.Make<ReplicatedLinks>();
    auto writer = rig.Make<ReplicatedWriter>();
    const NetStateRef linksRef = rig.Add(links.Handle());
    const NetStateRef writerRef = rig.Add(writer.Handle());
    auto first = rig.capture.Capture(1, rig.context);
    REQUIRE(first);
    CHECK((rig.capture.Changed().Size() == 2 && first.Value().batches == 2));
    CHECK((rig.store.Creation(linksRef) == 1 && rig.store.Creation(writerRef) == 1));

    // 평범하지 않은 것만 바뀐다.
    REQUIRE(rig.Get(writer).AddMark(4));
    auto second = rig.capture.Capture(2, rig.context);
    REQUIRE(second);
    CHECK((rig.capture.Changed().Size() == 1 && rig.store.Revision(writerRef) == 2));
    CHECK(rig.store.FieldRevisions(writerRef)[rig.FieldOf(writerRef, "speed")] == 1);
}

// 새 객체의 문자열을 담지 못하면 두 패스를 밀린다. 그사이 평범한 값은 이미 담겼다. 값이 그대로여도,
// 처음으로 되돌아가도, 마지막에는 모든 필드가 그 패스의 순번이다.
TEST(NetStateCapture_DelayedNewObjectsSendEveryField) {
    ReplicationTypes types;
    SystemAllocator system;
    NFailAllocator failing(system);
    {
        ScopedNetAllocatorOverride scope(failing);
        Rig rig(types);
        // 자리를 먼저 잡는다.
        auto other = rig.Make<ReplicatedWriter>();
        (void)rig.Add(other.Handle());
        REQUIRE(rig.capture.Capture(1, rig.context));
        for (const bool returns : {false, true}) {
            const uint32 base = returns ? 10 : 2;
            auto root = rig.Make<ReplicatedWriter>();
            ReplicatedWriter& writer = rig.Get(root);
            REQUIRE(writer.title.TryAssign("Ann"));
            writer.speed = 5;
            const NetStateRef ref = rig.Add(root.Handle());
            for (uint32 pass = 0; pass < 2; ++pass) {
                failing.FailFromAttempt(1);
                auto failed = rig.capture.Capture(base + pass, rig.context);
                failing.DisableFailure();
                REQUIRE(failed);
                CHECK((failed.Value().deferred == 1 && rig.capture.Changed().IsEmpty()));
                CHECK((rig.store.Creation(ref) == NetRevisionPending && rig.store.IsDirty(ref)));
                if (returns) {
                    REQUIRE(writer.SetSpeed(pass == 0 ? 9 : 5));
                }
            }

            REQUIRE(rig.capture.Capture(base + 2, rig.context));
            CHECK((rig.capture.Changed().Size() == 1 && rig.store.Creation(ref) == base + 2));
            for (const uint32 revision : rig.store.FieldRevisions(ref)) {
                CHECK(revision == base + 2);
            }
        }

        // 밀린 채로 끝낸다. 없어졌으면 처음 상태가 없으므로 빠진다.
        for (uint32 way = 0; way < 3; ++way) {
            auto root = rig.Make<ReplicatedWriter>();
            REQUIRE(rig.Get(root).title.TryAssign("Bob"));
            rig.Get(root).speed = 7;
            const NetStateRef ref = rig.Add(root.Handle());
            const uint32 base = 20 + way * 4;
            failing.FailFromAttempt(1);
            REQUIRE(rig.capture.Capture(base, rig.context));
            failing.DisableFailure();
            CHECK(rig.store.Creation(ref) == NetRevisionPending);
            if (way == 0) {
                CHECK(rig.capture.CaptureNow(root.Handle(), base + 1, rig.context));
                CHECK((rig.store.Creation(ref) == base + 1 && !rig.store.IsDirty(ref)));
                for (const uint32 revision : rig.store.FieldRevisions(ref)) {
                    CHECK(revision == base + 1);
                }
            } else if (way == 1) {
                const NetStateRef last = rig.capture.Finish(root.Handle(), base + 1, rig.context);
                CHECK((last == ref && rig.store.Revision(ref) == base + 1));
                rig.store.Remove(last);
            } else {
                const uint32 lost = rig.capture.LostCount();
                REQUIRE(rig.registry.RequestDestroy(rig.access, root.Handle()));
                REQUIRE(rig.capture.Capture(base + 1, rig.context));
                CHECK((rig.capture.LostCount() == lost + 1 && !rig.store.Contains(ref)));
            }
        }
    }

    CHECK(system.Stats().liveAllocations == 0);
}

// 자리를 하나라도 잡지 못하면 아무것도 하지 않고, 다음 패스에 모두 담는다.
TEST(NetStateCapture_JobsThatCannotBeMadeChangeNothing) {
    constexpr uint32 Count = 200;
    ReplicationTypes types;
    uint32 failures = 0;
    for (uint32 attempt = 1;; ++attempt) {
        SystemAllocator system;
        NFailAllocator failing(system);
        ScopedNetAllocatorOverride scope(failing);
        Rig rig(types);
        Array<RootRef<ReplicatedWriter>> roots(types.allocator);
        for (uint32 index = 0; index < Count; ++index) {
            REQUIRE(roots.TryPushBack(rig.Make<ReplicatedWriter>()));
            (void)rig.Add(roots[index].Handle());
        }

        failing.FailOnAttempt(attempt);
        const auto first = rig.capture.Capture(1, rig.context);
        failing.DisableFailure();
        if (first) {
            break;
        }

        ++failures;
        CHECK(first.Error() == ErrorCode::OutOfMemory);
        CHECK((rig.store.DirtyCount() == Count && rig.capture.Changed().IsEmpty()));
        CHECK(rig.store.PendingCreations() == Count);
        REQUIRE(rig.capture.Capture(1, rig.context)); // 순번도 쓰지 않았다
        CHECK(rig.capture.Changed().Size() == Count);
    }

    CHECK(failures >= 5); // 목록 하나와 작업 넷이다
}

// 앞 묶음이 담는 동안 다른 World의 문맥이 열려 다음 묶음을 빌리지 못한다. 앞의 것은 나가고 나머지는
// 다음 패스에 빠짐없이 나간다.
TEST(NetStateCapture_ABatchThatCannotBeReadStaysMarked) {
    constexpr uint32 Count = 9;
    ReplicationTypes types;
    Rig rig(types);
    rig.capture.LimitBatches(2, 2);
    struct Opener {
        SystemAllocator allocator;
        UniquePtr<ObjectAccessScope> scope;
        uint32 calls = 0;
        uint32 opensAt = 0;
    } opener;
    RootRef<ReplicatedReferences> roots[Count];
    NetStateRef refs[Count];
    for (uint32 index = 0; index < Count; ++index) {
        roots[index] = rig.Make<ReplicatedReferences>();
        rig.Get(roots[index]).count = static_cast<int32>(index) + 1;
        rig.Get(roots[index]).target = WeakObjectRef<Object>(roots[0].Handle());
        refs[index] = rig.Add(roots[index].Handle());
    }

    rig.references.user = &opener;
    rig.references.onFind = [](void* user) noexcept {
        auto& self = *static_cast<Opener*>(user);
        if (++self.calls == self.opensAt) {
            auto opened = UniquePtr<ObjectAccessScope>::TryMake(
                self.allocator, ObjectAccessContext{{0x4e534a42, 2}});
            CHECK(opened);
            self.scope = Move(opened.Value());
        }
    };
    opener.opensAt = 6; // 둘째 묶음의 둘째 객체다
    CHECK(rig.capture.Capture(1, rig.context).Error() == ErrorCode::WrongContext);
    opener.scope.Reset();
    CHECK((rig.capture.Changed().Size() == 8 && rig.store.DirtyCount() == 1));
    CHECK((rig.store.Creation(refs[7]) == 1 && rig.store.Creation(refs[8]) == NetRevisionPending));
    auto rest = rig.capture.Capture(2, rig.context);
    REQUIRE(rest);
    CHECK((rig.capture.Changed().Size() == 1 && rig.store.Creation(refs[8]) == 2));
    CHECK(rest.Value().objects == 1);

    // 이미 나간 것도 마찬가지다. 첫 객체에서 열면 첫 묶음만 나간다.
    for (uint32 index = 0; index < Count; ++index) {
        rig.Get(roots[index]).count += 100;
        rig.capture.MarkAllDirty(roots[index].Handle());
    }

    opener.calls = 0;
    opener.opensAt = 1;
    CHECK(rig.capture.Capture(3, rig.context).Error() == ErrorCode::WrongContext);
    opener.scope.Reset();
    CHECK((rig.capture.Changed().Size() == 4 && rig.store.DirtyCount() == Count - 4));
    REQUIRE(rig.capture.Capture(4, rig.context));
    CHECK((rig.capture.Changed().Size() == Count - 4 && rig.store.DirtyCount() == 0));
    const usize count = rig.FieldOf(refs[0], "count");
    for (uint32 index = 0; index < Count; ++index) {
        CHECK(rig.store.FieldRevisions(refs[index])[count] == (index < 4 ? 3u : 4u));
    }
}

// 여러 객체의 여러 필드가 한 패스에 처음 잘리고 거절된다. 알리는 순서와 센 수는 나누는 방법과
// 무관하다.
TEST(NetStateCapture_ClampsAreReportedInOrder) {
    constexpr uint32 Count = 7;
    ReplicationTypes types;
    NetJobWorkers workers(4);
    String expected(types.allocator);
    for (uint32 turn = 0; turn < 7; ++turn) {
        String text(types.allocator);
        LogCounter logs(types.allocator, &text);
        Rig rig(types);
        NetJobRunner jobs;
        if (turn == 0) {
            // 한 스레드에 한 작업이다.
        } else if (turn == 1) {
            jobs.SetElsewhere();
        } else if (turn == 2) {
            jobs.SetWorkers(&workers.scheduler);
        } else {
            jobs.SetShuffled(turn, 3);
        }

        rig.capture.LimitBatches(turn == 0 ? JobObjects : 1 + turn % 2, turn == 0 ? 64 : 3);
        RootRef<ReplicatedModel> roots[Count];
        for (uint32 index = 0; index < Count; ++index) {
            roots[index] = rig.Make<ReplicatedModel>();
            ReplicatedModel& model = rig.Get(roots[index]);
            // 뒤의 객체가 앞의 필드를 자른다. 필드가 아니라 객체가 먼저다.
            model.splitHit.damage = 5'000;
            model.alertness = index >= 2 ? 3.0f : 0.5f;
            model.health = index >= 4 ? 900 : 10;
            if (index >= 3) {
                REQUIRE(model.title.TryAssign("This title is longer than the limit"));
            }

            (void)rig.Add(roots[index].Handle());
        }

        REQUIRE(rig.capture.Capture(1, rig.context, &jobs));
        CHECK(rig.stats.Total(StatQuantizeClamped) == Count + 5 + 3);
        CHECK(rig.stats.Total(StatQuantizeRejected) == 4);
        if (turn == 0) {
            expected = Move(text);
            const StringView all = expected.View();
            const usize damage = all.Find("damage");
            const usize alertness = all.Find("alertness");
            const usize title = all.Find("title");
            const usize health = all.Find("health");
            CHECK((damage < alertness && alertness < title && title < health));
            CHECK(health != StringView::NotFound);
            CHECK(logs.warnings == 4);
        } else {
            CHECK(text.View() == expected.View());
        }

        // 같은 값으로 다시 잘리면 바뀌지 않아도 센다.
        for (const RootRef<ReplicatedModel>& root : roots) {
            rig.capture.MarkAllDirty(root.Handle());
        }

        auto again = rig.capture.Capture(2, rig.context, &jobs);
        REQUIRE(again);
        CHECK((rig.capture.Changed().IsEmpty() && again.Value().fields != 0));
        CHECK(rig.stats.Total(StatQuantizeClamped) == 2 * (Count + 5 + 3));
        CHECK(logs.warnings == 4);
    }
}

// 작업은 할당하지 않고, 자리를 잡은 뒤의 패스도 하지 않는다. 묶음마다의 시간은 모두 더한다.
TEST(NetStateCapture_JobsAllocateNothing) {
    constexpr uint32 Count = 40;
    ReplicationTypes types;
    SystemAllocator system;
    NFailAllocator failing(system);
    ScopedNetAllocatorOverride scope(failing);
    NetJobWorkers workers(2);
    Rig rig(types);
    rig.capture.LimitBatches(3, 4);
    NetJobRunner jobs;
    jobs.SetWorkers(&workers.scheduler);
    RootRef<ReplicatedModel> roots[Count];
    for (RootRef<ReplicatedModel>& root : roots) {
        root = rig.Make<ReplicatedModel>();
        (void)rig.Add(root.Handle());
    }

    const usize empty = rig.capture.MemoryBytes();
    REQUIRE(rig.capture.Capture(1, rig.context, &jobs));
    // 작업 넷의 자리도 센다. 작업 하나에 객체 64개의 상태 번호와 포인터가 든다.
    CHECK(rig.capture.MemoryBytes() - empty > 4 * 64 * (sizeof(NetStateRef) + sizeof(void*)));
    uint64 workNs = 0;
    uint64 lastNs = 0;
    for (uint32 pass = 2; pass < 8; ++pass) {
        for (const RootRef<ReplicatedModel>& root : roots) {
            rig.Get(root).velocity.x += 1.0;
            rig.Get(root).placement.translation.y += 1.0;
            rig.capture.MarkAllDirty(root.Handle());
        }

        const usize before = failing.Attempts();
        auto done = rig.capture.Capture(pass, rig.context, &jobs);
        REQUIRE(done);
        CHECK(failing.Attempts() == before);
        CHECK((done.Value().jobs == 14 && done.Value().batches == 4));
        CHECK(done.Value().offered == 3);
        CHECK(rig.capture.Changed().Size() == Count);
        workNs += done.Value().work.workNs;
        lastNs += jobs.LastTimes().workNs;
    }

    CHECK(workNs > lastNs);
}

// 담는 동안 표시하거나 더하거나 빼면 멈춘다. 조용히 잃은 변경은 나중에 찾을 수 없다.
enum class Meddling : uint8 {
    Nothing,
    MarkField,
    MarkAll,
    MarkUsers,
    Add,
    Remove,
    CaptureNow,
    Finish,
    Capture,
};

struct Probe {
    const char* mode;
    Meddling what;
};

constexpr Probe Probes[] = {
    {"net-capture-nothing", Meddling::Nothing},
    {"net-capture-mark-field", Meddling::MarkField},
    {"net-capture-mark-all", Meddling::MarkAll},
    {"net-capture-mark-users", Meddling::MarkUsers},
    {"net-capture-add", Meddling::Add},
    {"net-capture-remove", Meddling::Remove},
    {"net-capture-capture-now", Meddling::CaptureNow},
    {"net-capture-finish", Meddling::Finish},
    {"net-capture-capture", Meddling::Capture},
};

constexpr int ProbeFinished = 3;

struct Meddler {
    Rig* rig = nullptr;
    RootRef<ReplicatedReferences> asked;
    RootRef<ReplicatedWriter> other;
    RootRef<ReplicatedWriter> unknown;
    Meddling what = Meddling::Nothing;
    uint32 calls = 0;

    void Act() noexcept {
        ++calls;
        NetStateCapture& capture = rig->capture;
        switch (what) {
        case Meddling::Nothing:
            break;
        case Meddling::MarkField:
            (void)rig->Get(other).SetSpeed(static_cast<int32>(calls) + 50);
            break;
        case Meddling::MarkAll:
            capture.MarkAllDirty(other.Handle());
            break;
        case Meddling::MarkUsers:
            capture.MarkUsers(other.Handle());
            break;
        case Meddling::Add:
            (void)capture.Add(unknown.Handle(), NetStateOrigin::Spawned, rig->context);
            break;
        case Meddling::Remove:
            capture.Remove(other.Handle());
            break;
        case Meddling::CaptureNow:
            (void)capture.CaptureNow(other.Handle(), 9, rig->context);
            break;
        case Meddling::Finish:
            (void)capture.Finish(other.Handle(), 9, rig->context);
            break;
        case Meddling::Capture:
            (void)capture.Capture(9, rig->context);
            break;
        }
    }
};

void Meddle(Meddling what, int& result) noexcept {
    ReplicationTypes types;
    Rig rig(types);
    Meddler meddler;
    meddler.rig = &rig;
    meddler.what = what;
    meddler.asked = rig.Make<ReplicatedReferences>();
    meddler.other = rig.Make<ReplicatedWriter>();
    meddler.unknown = rig.Make<ReplicatedWriter>();
    rig.Get(meddler.asked).target = WeakObjectRef<Object>(meddler.other.Handle());
    (void)rig.Add(meddler.asked.Handle());
    (void)rig.Add(meddler.other.Handle());
    REQUIRE(rig.capture.Capture(1, rig.context));
    rig.capture.MarkAllDirty(meddler.asked.Handle());
    rig.references.user = &meddler;
    rig.references.onFind = [](void* user) noexcept { static_cast<Meddler*>(user)->Act(); };
    REQUIRE(rig.capture.Capture(2, rig.context));
    rig.references.onFind = nullptr;
    // 끝난 뒤에는 다시 할 수 있다.
    REQUIRE(rig.Get(meddler.other).SetSpeed(1));
    CHECK(rig.store.DirtyCount() == 1);
    result = meddler.calls != 0 ? ProbeFinished : 0;
}

int MeddlingProbe(int argc, const char* const* argv) noexcept {
    rocks::test::PrepareFatalTestProcess();
    for (int argument = 0; argument < argc; ++argument) {
        for (const Probe& probe : Probes) {
            if (strcmp(argv[argument], probe.mode) == 0) {
                int result = 0;
                Meddle(probe.what, result);
                return result;
            }
        }
    }

    return 0;
}

bool RegisterProbes() noexcept {
    bool registered = true;
    for (const Probe& probe : Probes) {
        registered = rocks::test::RegisterProcessProbe(probe.mode, &MeddlingProbe) && registered;
    }

    return registered;
}

const bool ProbesRegistered = RegisterProbes();

TEST(NetStateCapture_ChangingItWhileItReadsIsFatal) {
    if (!rocks::test::ProcessSpawnExpected()) {
        return;
    }

    REQUIRE(ProbesRegistered);
    char executable[4096];
    usize executableBytes = 0;
    REQUIRE(platform::GetExecutablePath(executable, sizeof(executable), executableBytes));
    constexpr char ProbeSwitch[] = "--process-probe";
    for (const Probe& probe : Probes) {
        const platform::ProcessArgument arguments[] = {{ProbeSwitch, sizeof(ProbeSwitch) - 1},
                                                       {probe.mode, strlen(probe.mode)}};
        platform::ProcessStartInfo info;
        info.executable = executable;
        info.executableBytes = executableBytes;
        info.arguments = arguments;
        info.argumentCount = sizeof(arguments) / sizeof(arguments[0]);
        info.output = platform::ProcessStreamMode::Null;
        info.error = platform::ProcessStreamMode::Pipe;
        char error[4096] = {};
        platform::ProcessRunOptions options;
        options.error = error;
        options.errorCapacity = sizeof(error) - 1;
        const platform::ProcessRunResult run = platform::RunProcess(info, options);
        REQUIRE((run.status && !run.timedOut));
        const bool finished =
            run.exit.kind == platform::ProcessExitKind::Exited && run.exit.code == ProbeFinished;
        const bool reported =
            strstr(error, "was marked, added or removed while NetStateCapture") != nullptr;
        const bool allowed = probe.what == Meddling::Nothing;
        CHECK((finished == allowed && reported == !allowed));
    }
}

} // namespace net_state_capture_job_tests_file
} // namespace rocks::net::test
