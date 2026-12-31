#include <AssetRuntime/AssetDiagnosticCode.h>
#include <ContentHashing/ContentHasher.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/NativeClass.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabBody.h>
#include <Prefab/PrefabModule.h>
#include <Prefab/PrefabRevision.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/EditorOnlyFixture.generated.h>
#include <WorldTestFixtures/LevelScriptFixture.generated.h>
#include <WorldTestFixtures/LevelScriptFixture.h>
#include <WorldTestFixtures/PrefabFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/SubobjectFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 프리팹 원형 본문 시험이다(Docs/Design/Prefab/08-Pf2ArchetypeData.ko.md 11.4·11.8절 PF2c): 노드
// 집합·정규 순서, 노드 정보와 NodeTable 대조, 입력 검사, 저장할 수 없는 노드·원형 밖 참조
// 거부(조용히 null로 쓰지 않는다), NodeGuid 규칙, 타입 지문 표, 노드 수 한도, contentRevision,
// 클래스 기본값 대비 차이, 복제 제외 필드, native 파생 노드.
using namespace rocks;
using world_fixture::PlainLevelScript;
using world_fixture::PrefabCacheActor;
using world_fixture::PrefabDeprecatedActor;
using world_fixture::PrefabTransientComponent;
using world_fixture::ReferenceProbeComponent;
using world_fixture::SaveActor;
using world_fixture::SaveComponent;
using world_fixture::SubobjectActor;

namespace prefab_body_tests_file {

namespace {

// 영속 상태를 더하지 않는 native 파생 Actor다(LP-D7 — 리플렉션 조상 배치로 저장된다).
class PrefabNativeActor final : public Actor {
    ROCKS_NATIVE_TYPE(PrefabNativeActor, Actor, 0x50524e4154495645ull, 0x4143544f52000001ull)

public:
    explicit PrefabNativeActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

constexpr uint64 PrefabContextKind = 0x505246ull;
// SaveActor·Component에 시험이 넣는 값이다(기본값과 다르다).
constexpr int32 ChangedScore = 9;
constexpr int32 CachedValue = 5;
constexpr int32 KeptValue = 6;
// SubobjectActor의 선언 subobject 수다(root·part·logic).
constexpr usize ActorSubobjects = 3;
// 콜백이 실패로 돌려주는 오류다.
constexpr ErrorCode CallbackError = ErrorCode::Busy;
// graph 값 한도(MaxPrefabTotalElements)를 넘는 배열 길이다.
constexpr usize OversizedValues = usize{MaxPrefabTotalElements} + 1;
// 노드 한도 시험의 Actor 수와 Actor마다 붙이는 Component 수다(Actor 하나에 몰지 않는다 — World의
// Component 이름 짓기가 Actor 안 Component 수에 비례한다). 합계 65 * 64 = 4160 > MaxPrefabNodes.
constexpr uint32 CrowdActors = 65;
constexpr uint32 CrowdComponentsPerActor = 63;
static_assert(CrowdActors * (CrowdComponentsPerActor + 1) > MaxPrefabNodes);
// SubobjectActor part에 시험이 넣는 값이다(subobject 기본값 DefaultPartSetting과 다르다).
constexpr int32 ChangedPartSetting = 11;

// World·Prefab·fixture 타입을 등록한 TypeRegistry다.
struct PrefabTypes {
    PrefabTypes() noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() && RegisterPrefabTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        if (registered) {
            auto native = RegisterNativeClass<PrefabNativeActor>(types);
            registered = native.IsOk();
            if (native) {
                nativeToken = native.Value();
            }
        }
    }

    ~PrefabTypes() {
        if (registered) {
            CHECK(types.Unregister(nativeToken).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken nativeToken{};
    bool registered = false;
};

// 시험 World 하나와 그 Level이다.
struct PrefabWorld {
    PrefabWorld(PrefabTypes& fixture, uint64 context) noexcept : fixture(fixture) {
        WorldDesc desc;
        desc.name = "PrefabBody";
        desc.context = {PrefabContextKind, context};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto made =
            UniquePtr<World>::TryMake(fixture.allocator, fixture.allocator, fixture.types, desc);
        REQUIRE(made);
        world = Move(made.Value());
        REQUIRE(world->Initialize());
        auto created = world->CreateLevel("Prefab");
        REQUIRE(created);
        level = created.Value();
    }

    ~PrefabWorld() {
        CHECK(world->Shutdown());
    }

    template <class T>
    ObjectHandle Spawn() noexcept {
        SpawnParams params;
        params.level = level;
        auto actor = world->SpawnActor<T>(params);
        CHECK(actor);
        return actor ? actor.Value() : ObjectHandle{};
    }

    template <class T>
    ObjectHandle Add(ObjectHandle actor) noexcept {
        auto component = world->AddComponent<T>(actor);
        CHECK(component);
        return component ? component.Value() : ObjectHandle{};
    }

    Guid EntityOf(ObjectHandle actor) noexcept {
        auto resolved = world->Objects().Resolve<Actor>(world->Access(), actor);
        CHECK(resolved);
        return resolved ? resolved.Value().Get().Value()->GetEntityGuid() : Guid{};
    }

    ErrorCode Encode(Span<const ObjectHandle> roots, PrefabBodyEncodeResult& out,
                     const PrefabNodeGuids& guids = {},
                     AssetDiagnostic* failure = nullptr) noexcept {
        auto done = EncodePrefabBody(fixture.allocator, world->Objects(), fixture.types,
                                     world->Access(), roots, guids, out, failure);
        return done ? ErrorCode::None : done.Error();
    }

    PrefabTypes& fixture;
    UniquePtr<World> world;
    ObjectHandle level;
};

// 노드 handle마다 정한 NodeGuid를 돌려주는 콜백 표다(fail이 None이 아니면 그 오류).
struct GuidTable {
    static constexpr usize Capacity = 8;
    ObjectHandle handles[Capacity];
    Guid guids[Capacity];
    usize count = 0;
    ErrorCode fail = ErrorCode::None;

    void Add(ObjectHandle handle, Guid guid) noexcept {
        REQUIRE(count < Capacity);
        handles[count] = handle;
        guids[count] = guid;
        ++count;
    }

    static Result<Guid> Lookup(ObjectHandle node, void* user) noexcept {
        auto* table = static_cast<GuidTable*>(user);
        if (table->fail != ErrorCode::None) {
            return Result<Guid>::Failure(table->fail);
        }

        for (usize index = 0; index < table->count; ++index) {
            if (table->handles[index] == node) {
                return Result<Guid>::Success(table->guids[index]);
            }
        }

        return Result<Guid>::Success(Guid{});
    }

    PrefabNodeGuids Guids() noexcept {
        return PrefabNodeGuids{&GuidTable::Lookup, this};
    }
};

// bytes에 field id(TLV 머리의 Guid — high·low LE)가 있는지다.
bool ContainsFieldId(Span<const uint8> bytes, Guid id) noexcept {
    uint8 key[sizeof(Guid)];
    for (usize index = 0; index < 8; ++index) {
        key[index] = static_cast<uint8>(id.high >> (8 * index));
        key[8 + index] = static_cast<uint8>(id.low >> (8 * index));
    }

    for (usize at = 0; at + sizeof(Guid) <= bytes.Size(); ++at) {
        bool same = true;
        for (usize index = 0; index < sizeof(Guid) && same; ++index) {
            same = bytes[at + index] == key[index];
        }

        if (same) {
            return true;
        }
    }

    return false;
}

template <class T>
Guid FieldIdOf(StringView name) noexcept {
    for (const FieldSchema& field : GeneratedType<T>::Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return field.id;
        }
    }

    return Guid{};
}

// body(World Actor 하나의 원형 본문)를 정책 없는 registry에 graph로 읽는다(entityGuid가 이어진다 —
// SpawnActor를 거치지 않고 entity 있는 Actor를 만든다).
RootRef<Object> LoadCopy(Allocator& allocator, ObjectRegistry& registry, TypeRegistry& types,
                         Span<const uint8> body) noexcept {
    auto loaded = LoadObjectGraph(allocator, registry, types, registry.OwnerAccess(), body);
    CHECK(loaded);
    return loaded ? Move(loaded.Value()) : RootRef<Object>{};
}

ErrorCode ErrorOf(const Result<void>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

// out이 비었는지다(실패하면 EncodePrefabBody가 비운다).
bool EncodeResultEmpty(const PrefabBodyEncodeResult& out) noexcept {
    return out.bytes.IsEmpty() && out.nodeInfo.IsEmpty() && out.softUses.IsEmpty() &&
           out.description.types.IsEmpty() && out.description.subobjects.IsEmpty() &&
           out.description.objectCount == 0;
}

ErrorCode Validate(Allocator& allocator, Span<const uint8> body, Span<const PrefabNodeInfo> info,
                   AssetDiagnosticCode expected) noexcept {
    AssetDiagnostic failure;
    auto done = ValidatePrefabNodeInfo(allocator, body, info, &failure);
    CHECK(done || failure.code == expected);
    return done ? ErrorCode::None : done.Error();
}

} // namespace

// 노드 정보는 본문 NodeTable과 같은 순서다: SubobjectActor(Object) 뒤 선언 subobject 셋
// (ClassSubobject — SubobjectGuid, 파생 NodeGuid). 대조는 길이·순서·종류·SubobjectGuid·파생
// NodeGuid·0·중복을 거부한다.
TEST(PrefabAsset_NodeInfoMustMatchNodeTable) {
    PrefabTypes fixture;
    REQUIRE(fixture.registered);
    PrefabWorld scene(fixture, 1);
    const ObjectHandle roots[] = {scene.Spawn<SubobjectActor>()};
    PrefabBodyEncodeResult encoded(fixture.allocator);
    REQUIRE(scene.Encode(roots, encoded) == ErrorCode::None);
    REQUIRE(encoded.nodeInfo.Size() == 1 + ActorSubobjects);
    CHECK(encoded.nodeInfo[0].kind == PrefabNodeKind::Object);
    CHECK(encoded.nodeInfo[0].node == scene.EntityOf(roots[0]));
    for (usize index = 1; index < encoded.nodeInfo.Size(); ++index) {
        const PrefabNodeInfo& info = encoded.nodeInfo[index];
        CHECK(info.kind == PrefabNodeKind::ClassSubobject && !(info.subobject == Guid{}));
        CHECK(info.node == PrefabSubobjectNodeGuid(encoded.nodeInfo[0].node, info.subobject));
    }

    Allocator& allocator = fixture.allocator;
    const Span<const uint8> body = encoded.bytes.View();
    CHECK(Validate(allocator, body, encoded.nodeInfo.View(), AssetDiagnosticCode::None) ==
          ErrorCode::None);
    const Span<const PrefabNodeInfo> all = encoded.nodeInfo.View();
    CHECK(Validate(allocator, body, {all.Data(), all.Size() - 1},
                   AssetDiagnosticCode::PrefabNodeTableMismatch) == ErrorCode::CorruptData);
    {
        Array<PrefabNodeInfo> longer(allocator);
        REQUIRE(longer.TryAppend(all));
        REQUIRE(longer.TryPushBack(
            PrefabNodeInfo{Guid{0x4c4f4e47ull, 1}, PrefabNodeKind::Object, Guid{}}));
        CHECK(Validate(allocator, body, longer.View(),
                       AssetDiagnosticCode::PrefabNodeTableMismatch) == ErrorCode::CorruptData);
    }

    // NodeTable 읽기 실패(자른 본문)도 PrefabNodeTableMismatch다(코드는 읽기 오류). 앞 실패의
    // 진단을 다시 써도 성공하면 비워진다.
    {
        AssetDiagnostic failure;
        auto cut = ValidatePrefabNodeInfo(allocator, {body.Data(), body.Size() - 1}, all, &failure);
        CHECK(!cut && cut.Error() == ErrorCode::CorruptData);
        CHECK(failure.code == AssetDiagnosticCode::PrefabNodeTableMismatch);
        CHECK(ValidatePrefabNodeInfo(allocator, body, all, &failure));
        CHECK(failure.code == AssetDiagnosticCode::None && failure.error == ErrorCode::None);
    }

    auto mutated = [&](auto&& change, AssetDiagnosticCode code) noexcept {
        Array<PrefabNodeInfo> copy(allocator);
        if (!copy.TryAppend(all)) {
            return ErrorCode::OutOfMemory;
        }

        change(copy);
        return Validate(allocator, body, copy.View(), code);
    };
    const AssetDiagnosticCode mismatch = AssetDiagnosticCode::PrefabNodeTableMismatch;
    // 순서: 두 subobject 행을 바꾼다.
    CHECK(mutated(
              [](Array<PrefabNodeInfo>& copy) noexcept {
                  const PrefabNodeInfo first = copy[1];
                  copy[1] = copy[2];
                  copy[2] = first;
              },
              mismatch) == ErrorCode::CorruptData);
    CHECK(
        mutated([](Array<PrefabNodeInfo>& copy) noexcept { copy[1].kind = PrefabNodeKind::Object; },
                mismatch) == ErrorCode::CorruptData);
    CHECK(mutated(
              [](Array<PrefabNodeInfo>& copy) noexcept {
                  copy[0].kind = PrefabNodeKind::ClassSubobject;
              },
              mismatch) == ErrorCode::CorruptData);
    CHECK(
        mutated([](Array<PrefabNodeInfo>& copy) noexcept { copy[1].subobject = copy[2].subobject; },
                mismatch) == ErrorCode::CorruptData);
    CHECK(
        mutated([](Array<PrefabNodeInfo>& copy) noexcept { copy[0].subobject = copy[1].subobject; },
                mismatch) == ErrorCode::CorruptData);
    // 파생 식과 다른 subobject NodeGuid, 소유 NodeGuid가 바뀌면 파생 값도 어긋난다.
    CHECK(mutated([](Array<PrefabNodeInfo>& copy) noexcept { copy[2].node = copy[1].node; },
                  mismatch) == ErrorCode::CorruptData);
    CHECK(mutated([](Array<PrefabNodeInfo>& copy) noexcept { copy[0].node.low ^= 1; }, mismatch) ==
          ErrorCode::CorruptData);
    CHECK(mutated([](Array<PrefabNodeInfo>& copy) noexcept { copy[0].node = Guid{}; }, mismatch) ==
          ErrorCode::CorruptData);
}

// 0·중복 NodeGuid는 PrefabDuplicateNodeGuid다(Object 노드 둘 — 두 Actor root).
TEST(PrefabAsset_NodeInfoRejectsZeroAndDuplicateGuids) {
    PrefabTypes fixture;
    REQUIRE(fixture.registered);
    PrefabWorld scene(fixture, 2);
    const ObjectHandle roots[] = {scene.Spawn<SaveActor>(), scene.Spawn<SaveActor>()};
    PrefabBodyEncodeResult encoded(fixture.allocator);
    REQUIRE(scene.Encode(roots, encoded) == ErrorCode::None);
    REQUIRE(encoded.nodeInfo.Size() == 2);
    Array<PrefabNodeInfo> copy(fixture.allocator);
    REQUIRE(copy.TryAppend(encoded.nodeInfo.View()));
    copy[1].node = copy[0].node;
    CHECK(Validate(fixture.allocator, encoded.bytes.View(), copy.View(),
                   AssetDiagnosticCode::PrefabDuplicateNodeGuid) == ErrorCode::CorruptData);
    copy[1].node = Guid{};
    CHECK(Validate(fixture.allocator, encoded.bytes.View(), copy.View(),
                   AssetDiagnosticCode::PrefabDuplicateNodeGuid) == ErrorCode::CorruptData);
}

// 입력 검사(범주 순서 — roots 순서와 무관): 빈 목록·null·stale InvalidArgument, 다른 Registry
// WrongContext, 중복 InvalidArgument(넷 다 진단 없음 — 앞 진단은 비우고 error만 담는다), Component
// root TypeMismatch·PrefabUnsaveableNode, Outer 있는 Actor InvalidArgument·PrefabUnsaveableNode,
// root끼리 같은 entityGuid PrefabDuplicateNodeGuid. 실패하면 out은 빈다.
TEST(PrefabAsset_RejectsBadRoots) {
    PrefabTypes fixture;
    REQUIRE(fixture.registered);
    PrefabWorld scene(fixture, 3);
    PrefabWorld other(fixture, 4);
    const ObjectHandle actor = scene.Spawn<SaveActor>();
    const ObjectHandle component = scene.Add<SaveComponent>(actor);
    const ObjectHandle foreign = other.Spawn<SaveActor>();
    const ObjectHandle doomed = scene.Spawn<SaveActor>();
    REQUIRE(scene.world->DestroyActor(doomed));
    REQUIRE(scene.world->Settle());
    PrefabBodyEncodeResult encoded(fixture.allocator);
    const ObjectHandle good[] = {actor};
    GuidTable table;
    table.Add(component, Guid{0x474f4f44ull, 1});
    REQUIRE(scene.Encode(good, encoded, table.Guids()) == ErrorCode::None);
    AssetDiagnostic failure;
    CHECK(scene.Encode({}, encoded, {}, &failure) == ErrorCode::InvalidArgument);
    CHECK(failure.code == AssetDiagnosticCode::None);
    CHECK(failure.error == ErrorCode::InvalidArgument);
    CHECK(EncodeResultEmpty(encoded));
    const ObjectHandle nulls[] = {ObjectHandle{}};
    CHECK(scene.Encode(nulls, encoded) == ErrorCode::InvalidArgument);
    const ObjectHandle stale[] = {doomed};
    CHECK(scene.Encode(stale, encoded) == ErrorCode::InvalidArgument);
    const ObjectHandle mixed[] = {actor, foreign};
    CHECK(scene.Encode(mixed, encoded) == ErrorCode::WrongContext);
    // null 범주가 다른 Registry 범주보다 먼저다(어느 순서로 주어도).
    const ObjectHandle foreignFirst[] = {foreign, ObjectHandle{}};
    const ObjectHandle nullFirst[] = {ObjectHandle{}, foreign};
    CHECK(scene.Encode(foreignFirst, encoded) == ErrorCode::InvalidArgument);
    CHECK(scene.Encode(nullFirst, encoded) == ErrorCode::InvalidArgument);
    const ObjectHandle part[] = {component};
    CHECK(scene.Encode(part, encoded, {}, &failure) == ErrorCode::TypeMismatch);
    CHECK(failure.code == AssetDiagnosticCode::PrefabUnsaveableNode);
    // 진단 없는 실패가 앞 진단을 남기지 않는다.
    const ObjectHandle twice[] = {actor, actor};
    CHECK(scene.Encode(twice, encoded, {}, &failure) == ErrorCode::InvalidArgument);
    CHECK(failure.code == AssetDiagnosticCode::None);
    CHECK(failure.error == ErrorCode::InvalidArgument);

    // Outer 있는 Actor: 정책 없는 Registry에서 Actor 아래 Actor를 만든다(World에는 그런 길이 없다).
    ObjectRegistry plain(fixture.allocator, fixture.types, {PrefabContextKind, 5});
    {
        const ObjectAccessContext access = plain.OwnerAccess();
        auto top = plain.NewObject<SaveActor>(access, GeneratedType<SaveActor>::Id());
        REQUIRE(top);
        auto inner = plain.NewObject<SaveActor>(access, GeneratedType<SaveActor>::Id(),
                                                top.Value().Handle(), "inner");
        REQUIRE(inner);
        const ObjectHandle nested[] = {inner.Value().Handle()};
        failure = AssetDiagnostic{};
        auto done = EncodePrefabBody(fixture.allocator, plain, fixture.types, access, nested, {},
                                     encoded, &failure);
        CHECK(!done && done.Error() == ErrorCode::InvalidArgument);
        CHECK(failure.code == AssetDiagnosticCode::PrefabUnsaveableNode);
        // Component root와 Outer 있는 Actor가 함께면 어느 순서로 주어도 Actor 범주(TypeMismatch)가
        // 먼저다.
        auto loose = plain.NewObject<SaveComponent>(access, GeneratedType<SaveComponent>::Id());
        REQUIRE(loose);
        const ObjectHandle innerFirst[] = {inner.Value().Handle(), loose.Value().Handle()};
        const ObjectHandle looseFirst[] = {loose.Value().Handle(), inner.Value().Handle()};
        CHECK(ErrorOf(EncodePrefabBody(fixture.allocator, plain, fixture.types, access, innerFirst,
                                       {}, encoded)) == ErrorCode::TypeMismatch);
        CHECK(ErrorOf(EncodePrefabBody(fixture.allocator, plain, fixture.types, access, looseFirst,
                                       {}, encoded)) == ErrorCode::TypeMismatch);

        // root끼리 같은 entityGuid: 같은 본문을 두 번 읽어 entity가 같은 Actor 둘을 만든다.
        const ObjectHandle single[] = {actor};
        PrefabBodyEncodeResult lone(fixture.allocator);
        REQUIRE(scene.Encode(single, lone, table.Guids()) == ErrorCode::None);
        RootRef<Object> first =
            LoadCopy(fixture.allocator, plain, fixture.types, lone.bytes.View());
        RootRef<Object> second =
            LoadCopy(fixture.allocator, plain, fixture.types, lone.bytes.View());
        const ObjectHandle same[] = {first.Handle(), second.Handle()};
        PrefabNodeGuids copies = table.Guids();
        failure = AssetDiagnostic{};
        CHECK(ErrorOf(EncodePrefabBody(fixture.allocator, plain, fixture.types, access, same,
                                       copies, encoded, &failure)) == ErrorCode::InvalidArgument);
        CHECK(failure.code == AssetDiagnosticCode::PrefabDuplicateNodeGuid);
        first.Reset();
        second.Reset();
    }

    CHECK(plain.Shutdown(plain.OwnerAccess()));
}

// 생성 출처 Runtime 노드(Docs/Design/Prefab 14.4절 PF5b — BeginPlay 뒤 AddComponent·SpawnActor)도
// 조용히 빼지 않고 Unsupported·PrefabUnsaveableNode로 거부한다(Component Inner·Actor root 모두).
TEST(PrefabAsset_RejectsRuntimeOriginNodes) {
    PrefabTypes fixture;
    REQUIRE(fixture.registered);
    PrefabWorld scene(fixture, 20);
    const ObjectHandle actor = scene.Spawn<SaveActor>();
    REQUIRE(scene.world->BeginPlay());
    const ObjectHandle part = scene.Add<SaveComponent>(actor);
    auto origin = scene.world->Objects().GetOrigin(scene.world->Access(), part);
    REQUIRE(origin);
    CHECK(origin.Value() == ObjectOrigin::Runtime);
    PrefabBodyEncodeResult encoded(fixture.allocator);
    AssetDiagnostic failure;
    const ObjectHandle owner[] = {actor};
    CHECK(scene.Encode(owner, encoded, {}, &failure) == ErrorCode::Unsupported);
    CHECK(failure.code == AssetDiagnosticCode::PrefabUnsaveableNode);
    CHECK(encoded.bytes.IsEmpty());

    const ObjectHandle running[] = {scene.Spawn<SaveActor>()};
    failure = AssetDiagnostic{};
    CHECK(scene.Encode(running, encoded, {}, &failure) == ErrorCode::Unsupported);
    CHECK(failure.code == AssetDiagnosticCode::PrefabUnsaveableNode);
}

// 저장할 수 없는 노드는 조용히 빼지 않고 거부한다: Deprecated 클래스 Actor root, Actor가 소유한
// Transient 클래스 Component(Inner), Actor가 소유한 Level·레벨 스크립트(정책 없는 registry —
// World에는 그런 길이 없다 — Docs/Design/LevelScript 11.8절). 모두
// Unsupported·PrefabUnsaveableNode. root 아닌 Actor 노드도 NodeGuid가 entityGuid라 entity 0이면
// PrefabDuplicateNodeGuid다.
TEST(PrefabAsset_RejectsUnsaveableNodes) {
    PrefabTypes fixture;
    REQUIRE(fixture.registered);
    PrefabWorld scene(fixture, 6);
    PrefabBodyEncodeResult encoded(fixture.allocator);
    AssetDiagnostic failure;
    const ObjectHandle deprecated[] = {scene.Spawn<PrefabDeprecatedActor>()};
    CHECK(scene.Encode(deprecated, encoded, {}, &failure) == ErrorCode::Unsupported);
    CHECK(failure.code == AssetDiagnosticCode::PrefabUnsaveableNode);

    const ObjectHandle actor = scene.Spawn<SaveActor>();
    (void)scene.Add<PrefabTransientComponent>(actor);
    const ObjectHandle owner[] = {actor};
    failure = AssetDiagnostic{};
    CHECK(scene.Encode(owner, encoded, {}, &failure) == ErrorCode::Unsupported);
    CHECK(failure.code == AssetDiagnosticCode::PrefabUnsaveableNode);
    CHECK(encoded.bytes.IsEmpty());

    const ObjectHandle plainActor[] = {scene.Spawn<SaveActor>()};
    PrefabBodyEncodeResult lone(fixture.allocator);
    REQUIRE(scene.Encode(plainActor, lone) == ErrorCode::None);
    ObjectRegistry plain(fixture.allocator, fixture.types, {PrefabContextKind, 19});
    {
        const ObjectAccessContext access = plain.OwnerAccess();
        RootRef<Object> copy = LoadCopy(fixture.allocator, plain, fixture.types, lone.bytes.View());
        const ObjectHandle copied[] = {copy.Handle()};
        REQUIRE(
            EncodePrefabBody(fixture.allocator, plain, fixture.types, access, copied, {}, encoded));
        auto level =
            plain.NewObject<Level>(access, GeneratedType<Level>::Id(), copy.Handle(), "level");
        REQUIRE(level);
        failure = AssetDiagnostic{};
        CHECK(ErrorOf(EncodePrefabBody(fixture.allocator, plain, fixture.types, access, copied, {},
                                       encoded, &failure)) == ErrorCode::Unsupported);
        CHECK(failure.code == AssetDiagnosticCode::PrefabUnsaveableNode);

        RootRef<Object> host = LoadCopy(fixture.allocator, plain, fixture.types, lone.bytes.View());
        const ObjectHandle hosts[] = {host.Handle()};
        auto script = plain.NewObject<PlainLevelScript>(
            access, GeneratedType<PlainLevelScript>::Id(), host.Handle(), "script");
        REQUIRE(script);
        failure = AssetDiagnostic{};
        CHECK(ErrorOf(EncodePrefabBody(fixture.allocator, plain, fixture.types, access, hosts, {},
                                       encoded, &failure)) == ErrorCode::Unsupported);
        CHECK(failure.code == AssetDiagnosticCode::PrefabUnsaveableNode);

        RootRef<Object> other =
            LoadCopy(fixture.allocator, plain, fixture.types, lone.bytes.View());
        const ObjectHandle others[] = {other.Handle()};
        auto nested = plain.NewObject<SaveActor>(access, GeneratedType<SaveActor>::Id(),
                                                 other.Handle(), "nested");
        REQUIRE(nested);
        failure = AssetDiagnostic{};
        CHECK(ErrorOf(EncodePrefabBody(fixture.allocator, plain, fixture.types, access, others, {},
                                       encoded, &failure)) == ErrorCode::InvalidArgument);
        CHECK(failure.code == AssetDiagnosticCode::PrefabDuplicateNodeGuid);
        copy.Reset();
        host.Reset();
        other.Reset();
    }

    CHECK(plain.Shutdown(plain.OwnerAccess()));
}

// native 파생 Actor는 저장한다(리플렉션 조상 배치 — LP-D7). 본문을 graph로 읽으면 native 타입으로
// 돌아온다.
TEST(PrefabAsset_NativeDerivedNodesRoundTrip) {
    PrefabTypes fixture;
    REQUIRE(fixture.registered);
    PrefabWorld scene(fixture, 7);
    const ObjectHandle roots[] = {scene.Spawn<PrefabNativeActor>()};
    PrefabBodyEncodeResult encoded(fixture.allocator);
    REQUIRE(scene.Encode(roots, encoded) == ErrorCode::None);
    REQUIRE(encoded.nodeInfo.Size() == 1);
    CHECK(encoded.nodeInfo[0].node == scene.EntityOf(roots[0]));

    ObjectRegistry target(fixture.allocator, fixture.types, {PrefabContextKind, 8});
    {
        const ObjectAccessContext access = target.OwnerAccess();
        auto loaded =
            LoadObjectGraph(fixture.allocator, target, fixture.types, access, encoded.bytes.View());
        REQUIRE(loaded);
        auto type = target.AcquireType(access, loaded.Value().Handle());
        REQUIRE(type);
        CHECK(type.Value().Schema().id == PrefabNativeActor::StaticTypeId);
    }

    CHECK(target.Shutdown(target.OwnerAccess()));
}

// 원형 밖 World 참조는 거부한다(조용히 null로 쓰지 않는다): 다른 Actor로의 강한 참조, weak 참조,
// 밖 Actor의 Transient 클래스 Component 참조(Keep — 묻기 전에 null이 되지 않는다), 밖 entity의
// SoftEntityId. 모두 InvalidArgument·PrefabExternalReference. 원형 안 entity의 SoftEntityId는 된다.
TEST(PrefabAsset_RejectsExternalWorldReference) {
    PrefabTypes fixture;
    REQUIRE(fixture.registered);
    PrefabWorld scene(fixture, 9);
    World& world = *scene.world;
    const ObjectHandle inside = scene.Spawn<SaveActor>();
    const ObjectHandle probe = scene.Add<ReferenceProbeComponent>(inside);
    const ObjectHandle outside = scene.Spawn<SaveActor>();
    const ObjectHandle transient = scene.Add<PrefabTransientComponent>(outside);
    const ObjectHandle roots[] = {inside};
    GuidTable table;
    table.Add(probe, Guid{0x50524f4245000000ull, 1});
    const PrefabNodeGuids guids = table.Guids();
    PrefabBodyEncodeResult encoded(fixture.allocator);
    REQUIRE(scene.Encode(roots, encoded, guids) == ErrorCode::None);

    auto rejected = [&]() noexcept {
        AssetDiagnostic failure;
        const ErrorCode error = scene.Encode(roots, encoded, guids, &failure);
        CHECK(failure.code == AssetDiagnosticCode::PrefabExternalReference);
        CHECK(EncodeResultEmpty(encoded));
        return error;
    };
    auto setStrong = [&](ObjectHandle target) noexcept {
        REQUIRE(world.With<ReferenceProbeComponent>(
            probe, [&](ReferenceProbeComponent& value) noexcept {
                return world.Objects().SetReference(world.Access(), probe, value.strong, target);
            }));
    };
    setStrong(outside);
    CHECK(rejected() == ErrorCode::InvalidArgument);
    setStrong(transient);
    CHECK(rejected() == ErrorCode::InvalidArgument);
    setStrong(ObjectHandle{});
    REQUIRE(
        world.With<ReferenceProbeComponent>(probe, [&](ReferenceProbeComponent& value) noexcept {
            value.weak = WeakObjectRef<Object>(outside);
        }));
    CHECK(rejected() == ErrorCode::InvalidArgument);
    REQUIRE(world.With<ReferenceProbeComponent>(
        probe, [&](ReferenceProbeComponent& value) noexcept { value.weak = {}; }));
    REQUIRE(scene.Encode(roots, encoded, guids) == ErrorCode::None);

    const Guid outsideEntity = scene.EntityOf(outside);
    const Guid insideEntity = scene.EntityOf(inside);
    REQUIRE(world.With<SaveActor>(
        inside, [&](SaveActor& value) noexcept { value.target.entity = outsideEntity; }));
    CHECK(rejected() == ErrorCode::InvalidArgument);
    REQUIRE(world.With<SaveActor>(
        inside, [&](SaveActor& value) noexcept { value.target.entity = insideEntity; }));
    CHECK(scene.Encode(roots, encoded, guids) == ErrorCode::None);
}

// roots 순서는 byte를 바꾸지 않는다(root NodeGuid 순으로 정렬한다).
TEST(PrefabAsset_RootOrderDoesNotChangeBytes) {
    PrefabTypes fixture;
    REQUIRE(fixture.registered);
    PrefabWorld scene(fixture, 10);
    const ObjectHandle first = scene.Spawn<SubobjectActor>();
    const ObjectHandle second = scene.Spawn<SaveActor>();
    const ObjectHandle forward[] = {first, second};
    const ObjectHandle backward[] = {second, first};
    PrefabBodyEncodeResult one(fixture.allocator);
    PrefabBodyEncodeResult two(fixture.allocator);
    REQUIRE(scene.Encode(forward, one) == ErrorCode::None);
    REQUIRE(scene.Encode(backward, two) == ErrorCode::None);
    REQUIRE(one.bytes.Size() == two.bytes.Size());
    bool same = true;
    for (usize index = 0; index < one.bytes.Size() && same; ++index) {
        same = one.bytes[index] == two.bytes[index];
    }

    CHECK(same);
    REQUIRE(one.nodeInfo.Size() == two.nodeInfo.Size());
    for (usize index = 0; index < one.nodeInfo.Size(); ++index) {
        CHECK(one.nodeInfo[index].node == two.nodeInfo[index].node);
    }

    CHECK(ComputePrefabContentRevision(one.bytes.View(), one.nodeInfo.View()) ==
          ComputePrefabContentRevision(two.bytes.View(), two.nodeInfo.View()));
}

// NodeGuid 규칙: Actor는 entityGuid(0이면 PrefabDuplicateNodeGuid), Actor가 더한 Component는
// 콜백(없으면 InvalidArgument, 실패는 그 오류, 0·겹침은 PrefabDuplicateNodeGuid).
TEST(PrefabAsset_NodeGuidRules) {
    PrefabTypes fixture;
    REQUIRE(fixture.registered);
    PrefabWorld scene(fixture, 11);
    const ObjectHandle actor = scene.Spawn<SaveActor>();
    const ObjectHandle part = scene.Add<SaveComponent>(actor);
    const ObjectHandle roots[] = {actor};
    PrefabBodyEncodeResult encoded(fixture.allocator);
    CHECK(scene.Encode(roots, encoded) == ErrorCode::InvalidArgument);

    GuidTable table;
    constexpr Guid PartGuid{0x5041525447554944ull, 1};
    table.Add(part, PartGuid);
    REQUIRE(scene.Encode(roots, encoded, table.Guids()) == ErrorCode::None);
    REQUIRE(encoded.nodeInfo.Size() == 2);
    CHECK(encoded.nodeInfo[1].node == PartGuid);

    table.fail = CallbackError;
    CHECK(scene.Encode(roots, encoded, table.Guids()) == CallbackError);
    table.fail = ErrorCode::None;
    AssetDiagnostic failure;
    table.guids[0] = scene.EntityOf(actor);
    CHECK(scene.Encode(roots, encoded, table.Guids(), &failure) == ErrorCode::InvalidArgument);
    CHECK(failure.code == AssetDiagnosticCode::PrefabDuplicateNodeGuid);
    table.guids[0] = Guid{};
    failure = AssetDiagnostic{};
    CHECK(scene.Encode(roots, encoded, table.Guids(), &failure) == ErrorCode::InvalidArgument);
    CHECK(failure.code == AssetDiagnosticCode::PrefabDuplicateNodeGuid);

    // entityGuid 0인 Actor(정책 없는 Registry에서 만든 — SpawnActor를 거치지 않은 객체).
    ObjectRegistry plain(fixture.allocator, fixture.types, {PrefabContextKind, 12});
    {
        const ObjectAccessContext access = plain.OwnerAccess();
        auto bare = plain.NewObject<SaveActor>(access, GeneratedType<SaveActor>::Id());
        REQUIRE(bare);
        const ObjectHandle zero[] = {bare.Value().Handle()};
        failure = AssetDiagnostic{};
        auto done = EncodePrefabBody(fixture.allocator, plain, fixture.types, access, zero, {},
                                     encoded, &failure);
        CHECK(!done && done.Error() == ErrorCode::InvalidArgument);
        CHECK(failure.code == AssetDiagnosticCode::PrefabDuplicateNodeGuid);
    }

    CHECK(plain.Shutdown(plain.OwnerAccess()));
}

// 본문 타입 표는 노드 타입마다 지문 행(TypeId 정렬, 클래스 기본값 지문), 선언 subobject마다
// subobject 기본값 행을 담는다.
TEST(PrefabAsset_BodyTablesCarryTypeFingerprints) {
    PrefabTypes fixture;
    REQUIRE(fixture.registered);
    PrefabWorld scene(fixture, 13);
    const ObjectHandle roots[] = {scene.Spawn<SubobjectActor>(), scene.Spawn<SaveActor>()};
    PrefabBodyEncodeResult encoded(fixture.allocator);
    REQUIRE(scene.Encode(roots, encoded) == ErrorCode::None);
    const WorldBodyDescription& description = encoded.description;
    CHECK(description.objectCount == encoded.nodeInfo.Size());
    bool saveActor = false;
    bool subobjectActor = false;
    for (usize index = 0; index < description.types.Size(); ++index) {
        const WorldBodyType& row = description.types[index];
        if (index != 0) {
            const Guid& previous = description.types[index - 1].type;
            CHECK(previous.high < row.type.high ||
                  (previous.high == row.type.high && previous.low < row.type.low));
        }

        if (row.type == GeneratedType<SaveActor>::Id()) {
            saveActor = !(row.classDefaults == ContentHash{});
        }

        subobjectActor = subobjectActor || row.type == GeneratedType<SubobjectActor>::Id();
    }

    CHECK(saveActor && subobjectActor);
    REQUIRE(description.subobjects.Size() == ActorSubobjects);
    for (const WorldBodySubobject& row : description.subobjects) {
        CHECK(row.owner == GeneratedType<SubobjectActor>::Id());
    }
}

// 노드 수 한도: MaxPrefabNodes보다 많은 노드(Actor 여럿과 그 Component)는 graph 저장 전에
// CapacityExceeded·PrefabNodeLimit이다. 다른 graph 한도(원소 누계) 초과는 CapacityExceeded이고
// 진단이 PrefabNodeLimit이 아니다.
TEST(PrefabAsset_NodeLimitIsCapacityExceeded) {
    PrefabTypes fixture;
    REQUIRE(fixture.registered);
    PrefabWorld scene(fixture, 14);
    Array<ObjectHandle> many(fixture.allocator);
    REQUIRE(many.TryReserve(CrowdActors));
    for (uint32 actor = 0; actor < CrowdActors; ++actor) {
        const ObjectHandle crowded = scene.Spawn<SaveActor>();
        REQUIRE(many.TryPushBack(crowded));
        for (uint32 index = 0; index < CrowdComponentsPerActor; ++index) {
            (void)scene.Add<SaveComponent>(crowded);
        }
    }

    PrefabBodyEncodeResult encoded(fixture.allocator);
    AssetDiagnostic failure;
    CHECK(scene.Encode(many.View(), encoded, {}, &failure) == ErrorCode::CapacityExceeded);
    CHECK(failure.code == AssetDiagnosticCode::PrefabNodeLimit);

    const ObjectHandle heavy = scene.Spawn<SaveActor>();
    const ObjectHandle part = scene.Add<SaveComponent>(heavy);
    REQUIRE(scene.world->With<SaveComponent>(part, [&](SaveComponent& value) noexcept {
        return value.values.TryResize(OversizedValues);
    }));
    GuidTable table;
    table.Add(part, Guid{0x4845415659000000ull, 1});
    const ObjectHandle large[] = {heavy};
    failure = AssetDiagnostic{};
    CHECK(scene.Encode(large, encoded, table.Guids(), &failure) == ErrorCode::CapacityExceeded);
    CHECK(failure.code != AssetDiagnosticCode::PrefabNodeLimit);
}

// contentRevision은 같은 입력이면 같고 본문 byte·노드 정보가 바뀌면 바뀐다.
TEST(PrefabAsset_ContentRevisionDeterministic) {
    PrefabTypes fixture;
    REQUIRE(fixture.registered);
    PrefabWorld scene(fixture, 15);
    const ObjectHandle roots[] = {scene.Spawn<SubobjectActor>()};
    PrefabBodyEncodeResult encoded(fixture.allocator);
    REQUIRE(scene.Encode(roots, encoded) == ErrorCode::None);
    const ContentHash base =
        ComputePrefabContentRevision(encoded.bytes.View(), encoded.nodeInfo.View());
    CHECK(!(base == ContentHash{}));
    CHECK(base == ComputePrefabContentRevision(encoded.bytes.View(), encoded.nodeInfo.View()));
    PrefabBodyEncodeResult again(fixture.allocator);
    REQUIRE(scene.Encode(roots, again) == ErrorCode::None);
    CHECK(base == ComputePrefabContentRevision(again.bytes.View(), again.nodeInfo.View()));

    // 형식 고정(11.4절·15.3절 v2 byte열): 도메인 길이 u32 LE·byte, 본문 길이 u64 LE·byte, 노드 수
    // u32 LE, 노드마다 GuidBytes(node)·kind 1 byte·GuidBytes(subobject), 빈 구성(base 0 16 byte, 빈
    // override 집합 u32 0 일곱, nested 수 0, crossReferences 수 0).
    {
        auto little = [](ContentHasher& hasher, uint64 value, usize size) noexcept {
            uint8 bytes[sizeof(uint64)];
            for (usize index = 0; index < size; ++index) {
                bytes[index] = static_cast<uint8>(value >> (8 * index));
            }

            hasher.Update(Span<const uint8>(bytes, size));
        };
        const StringView domain("Rocks.Prefab.Content.v2");
        ContentHasher hasher;
        little(hasher, domain.ByteCount(), sizeof(uint32));
        hasher.Update(
            Span<const uint8>(reinterpret_cast<const uint8*>(domain.Data()), domain.ByteCount()));
        little(hasher, encoded.bytes.Size(), sizeof(uint64));
        hasher.Update(encoded.bytes.View());
        little(hasher, encoded.nodeInfo.Size(), sizeof(uint32));
        for (const PrefabNodeInfo& info : encoded.nodeInfo) {
            hasher.Update(GuidBytes(info.node).View());
            const uint8 kind = static_cast<uint8>(info.kind);
            hasher.Update(Span<const uint8>(&kind, 1));
            hasher.Update(GuidBytes(info.subobject).View());
        }

        hasher.Update(GuidBytes(Guid{}).View());
        constexpr usize EmptyCompositionCounts = 7 + 2;
        for (usize index = 0; index < EmptyCompositionCounts; ++index) {
            little(hasher, 0, sizeof(uint32));
        }

        CHECK(base == hasher.Finish());
    }

    again.bytes[again.bytes.Size() - 1] ^= 1;
    CHECK(!(base == ComputePrefabContentRevision(again.bytes.View(), again.nodeInfo.View())));
    encoded.nodeInfo[1].kind = PrefabNodeKind::Object;
    CHECK(!(base == ComputePrefabContentRevision(encoded.bytes.View(), encoded.nodeInfo.View())));
    const Span<const PrefabNodeInfo> fewer{encoded.nodeInfo.Data(), encoded.nodeInfo.Size() - 1};
    CHECK(!(base == ComputePrefabContentRevision(encoded.bytes.View(), fewer)));

    // golden(형식과 해시 알고리즘 고정): 고정 입력의 기대 값이다(시험 밖 BLAKE3 계산).
    {
        const uint8 body[] = {1, 2, 3};
        PrefabNodeInfo nodes[2];
        nodes[0].node = Guid{0x0102030405060708ull, 0x1112131415161718ull};
        nodes[1].node = Guid{0xAull, 0xBull};
        nodes[1].kind = PrefabNodeKind::ClassSubobject;
        nodes[1].subobject = Guid{0xCull, 0xDull};
        auto golden = ContentHash::ParseHex(
            "16fcb02fc364677e859457da759ce35cd932d0c21ded3a176d3daf17d84f3a2d");
        REQUIRE(golden);
        CHECK(ComputePrefabContentRevision(Span<const uint8>(body),
                                           Span<const PrefabNodeInfo>(nodes)) == golden.Value());
    }
}

// 노드 Record는 클래스 기본값 레코드 대비 차이다: 기본값 그대로인 score는 본문에 없고, 바꾸면
// 있다. 선언 subobject 노드는 subobject 기본값 레코드 대비 차이다: part.setting이 subobject
// 기본값(DefaultPartSetting — 클래스 기본값 0과 다르다) 그대로면 setting은 본문에 없고, 바꾸면
// 있다.
TEST(PrefabAsset_BodyIsDiffAgainstClassRecord) {
    PrefabTypes fixture;
    REQUIRE(fixture.registered);
    PrefabWorld scene(fixture, 16);
    const ObjectHandle actor = scene.Spawn<SaveActor>();
    const ObjectHandle roots[] = {actor};
    const Guid score = FieldIdOf<SaveActor>("score");
    REQUIRE(!(score == Guid{}));
    PrefabBodyEncodeResult plain(fixture.allocator);
    REQUIRE(scene.Encode(roots, plain) == ErrorCode::None);
    CHECK(!ContainsFieldId(plain.bytes.View(), score));
    REQUIRE(scene.world->With<SaveActor>(
        actor, [&](SaveActor& value) noexcept { value.score = ChangedScore; }));
    PrefabBodyEncodeResult changed(fixture.allocator);
    REQUIRE(scene.Encode(roots, changed) == ErrorCode::None);
    CHECK(ContainsFieldId(changed.bytes.View(), score));

    const ObjectHandle owner = scene.Spawn<SubobjectActor>();
    const ObjectHandle owners[] = {owner};
    const Guid setting = FieldIdOf<world_fixture::SubobjectSceneComponent>("setting");
    REQUIRE(!(setting == Guid{}));
    PrefabBodyEncodeResult defaults(fixture.allocator);
    REQUIRE(scene.Encode(owners, defaults) == ErrorCode::None);
    CHECK(!ContainsFieldId(defaults.bytes.View(), setting));
    ObjectHandle part{};
    REQUIRE(scene.world->With<SubobjectActor>(
        owner, [&](SubobjectActor& value) noexcept { part = value.Part(); }));
    REQUIRE(scene.world->With<world_fixture::SubobjectSceneComponent>(
        part, [&](world_fixture::SubobjectSceneComponent& value) noexcept {
            value.setting = ChangedPartSetting;
        }));
    PrefabBodyEncodeResult edited(fixture.allocator);
    REQUIRE(scene.Encode(owners, edited) == ErrorCode::None);
    CHECK(ContainsFieldId(edited.bytes.View(), setting));
}

// 노드·쿠킹 칸 배열의 리플렉션 상한(MaxElements 리터럴)은 이름 있는 한도와 같다(Docs/Design/
// Prefab/30-Pf8cPartialGraphs.ko.md 16.38.1절 E6 — 쿠킹 원형은 부분 그래프 합이라 편집기 본문
// 한도보다 크다).
TEST(PrefabAsset_NodeInfoMaxElementsMatchesLimit) {
    struct Expected {
        StringView name;
        uint32 limit;
    };
    const Expected asset[] = {
        {"nodeInfo", MaxPrefabCookedNodes},      {"cookedNodePaths", MaxPrefabCookedNodes},
        {"cookedPaths", MaxPrefabCookedPaths},   {"cookedPathAliases", MaxPrefabCookedPathAliases},
        {"cookedAliases", MaxPrefabNodeAliases}, {"cookedGraphs", MaxPrefabGraphs}};
    for (const Expected& expected : asset) {
        bool found = false;
        for (const FieldSchema& field : GeneratedType<PrefabAsset>::Schema().fields) {
            if (StringView(field.name.Data(), field.name.Size()) == expected.name) {
                found = true;
                CHECK(field.maxElements == expected.limit);
            }
        }

        CHECK(found);
    }

    bool imports = false;
    for (const FieldSchema& field : GeneratedType<PrefabCookedGraph>::Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == "imports") {
            imports = true;
            CHECK(field.maxElements == MaxPrefabGraphImports);
        }
    }

    CHECK(imports);
    CHECK(MaxPrefabCookedNodes >= MaxPrefabNodes);
}

// 복제 제외(DuplicateTransient) 필드는 원형 본문에 남고(편집으로 열면 돌아온다), spawn처럼
// skippedFlags로 읽으면 원형 값을 쓰지 않는다(기준 값으로 남는다).
TEST(PrefabAsset_DuplicateTransientKeptInBodyExcludedAtSpawn) {
    PrefabTypes fixture;
    REQUIRE(fixture.registered);
    PrefabWorld scene(fixture, 17);
    const ObjectHandle actor = scene.Spawn<PrefabCacheActor>();
    REQUIRE(scene.world->With<PrefabCacheActor>(actor, [&](PrefabCacheActor& value) noexcept {
        value.cached = CachedValue;
        value.kept = KeptValue;
    }));
    const ObjectHandle roots[] = {actor};
    PrefabBodyEncodeResult encoded(fixture.allocator);
    REQUIRE(scene.Encode(roots, encoded) == ErrorCode::None);
    CHECK(ContainsFieldId(encoded.bytes.View(), FieldIdOf<PrefabCacheActor>("cached")));

    auto load = [&](uint32 skipped, int32& cached, int32& kept) noexcept {
        ObjectRegistry target(fixture.allocator, fixture.types, {PrefabContextKind, 18});
        {
            const ObjectAccessContext access = target.OwnerAccess();
            ObjectGraphLoadOptions options;
            options.policy.skippedFlags = skipped;
            auto loaded = LoadObjectGraph(fixture.allocator, target, fixture.types, access,
                                          encoded.bytes.View(), options);
            REQUIRE(loaded);
            auto value = target.Resolve<PrefabCacheActor>(access, loaded.Value().Handle());
            REQUIRE(value);
            cached = value.Value().Get().Value()->cached;
            kept = value.Value().Get().Value()->kept;
        }

        CHECK(target.Shutdown(target.OwnerAccess()));
    };
    int32 cached = 0;
    int32 kept = 0;
    load(0, cached, kept);
    CHECK(cached == CachedValue && kept == KeptValue);
    load(static_cast<uint32>(FieldFlags::DuplicateTransient), cached, kept);
    CHECK(cached == 0 && kept == KeptValue);
}

} // namespace prefab_body_tests_file
