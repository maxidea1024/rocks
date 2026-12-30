#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Object/SubobjectDefaultsContext.h>
#include <ObjectSerialization/ClassDefaults.h>
#include <Object/FieldCodecHooks.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Serialization/Record.h>
#include <TestSupport/Test.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <World/WorldCreationPermit.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/WorldTypes.generated.h>
#include <WorldTestFixtures/AssetReferenceFixture.generated.h>
#include <WorldTestFixtures/SubobjectFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 상속 subobject 형 교체(SubobjectClass — Docs/Design/Prefab 16.40절 PF1f2)의 World 시험이다:
// SpawnActor가 펼친 표의 교체 형으로 subobject를 만들고(Root 항목 포함 — Spawn Transform·부착·
// 등록), base hook 뒤에 파생 hook의 With<U>가 돌며, 교체하지 않은 클래스의 With<U>는
// InvalidArgument(instancing·기록 두 모드)다. 파괴 시 교체 항목 필드를 비우고, 레벨 저장·로드가
// 형과 파생 필드 값을 잇는다. 교체를 더하거나 뺀 뒤 옛 저장본도 열린다(표 형이 이긴다 — 진단
// SubobjectTypeChanged, 빠진 파생 필드는 모르는 필드 규칙). 버전·migrate는 저장 형 기준이다. 저장
// 형이 미등록이면 NotFound(모르는 노드 타입 건너뛰기면 Record를 적용하지 않고
// SubobjectRecordSkipped), 클래스가 아니면 CorruptData이고, 소유 필드 형의 파생이 아니어도 ID로
// 읽는다(개정 174).
namespace rocks::test::world_subobject_class_tests_file {

using world_fixture::SubobjectActor;
using world_fixture::SubobjectFancySceneComponent;
using world_fixture::SubobjectLogicComponent;
using world_fixture::SubobjectQuietLogicComponent;
using world_fixture::SubobjectSceneComponent;
using world_fixture::SubobjectSwapActor;
using world_fixture::SubobjectUnswappedActor;

namespace {

// 레벨 저장본을 원본이 살아 있는 World에 다시 편입할 때의 레벨 인스턴스 Guid 앞 절반이다(Entity
// ID가 겹치지 않게 — 뒤 절반은 편입마다 다르게 준다).
constexpr uint64 ReloadInstanceHigh = 0x5357415052454C44ull;
// 저장 방식 둘(전부 저장·Editor 차이 저장)이다.
constexpr GraphBaseline SaveBaselines[] = {GraphBaseline::None, GraphBaseline::Editor};
// 교체를 바꾸는 시험의 별칭 클래스 ID·도구 이름이다(SwapActor 스키마를 복사해 표 형만 바꾼다).
constexpr TypeId AliasActorType{0x5357415041534C31ull, 1};
constexpr char AliasToolName[] = "SubobjectClassAliasActor";
// 본문 값으로 준 shine이다(기본값과 다르다).
constexpr int32 AuthoredShine = 5;
// 펼친 표 항목 수다(root → part → logic).
constexpr usize DeclaredCount = 3;
// Record envelope header 안 schema Guid의 위치·크기다(magic 8 + envelope version 4 — Record.h).
constexpr usize RecordSchemaOffset = 12;
constexpr usize RecordSchemaBytes = 16;
constexpr char RecordMagic[] = "ROCKSREC";
constexpr usize RecordMagicBytes = sizeof(RecordMagic) - 1;
// Record header 안 schema version(u32 little-endian)의 위치다(schema Guid 뒤 — Record.h).
constexpr usize RecordVersionOffset = 28;
constexpr usize RecordVersionBytes = 4;
constexpr uint32 BitsPerByte = 8;
constexpr uint32 ByteMask = 0xFF;
// 저장 형을 등록되지 않은 형으로 바꾸는 시험의 형 ID다.
constexpr TypeId UnknownStoredType{0x5357415055534B31ull, 1};
// 저장 형 버전·migrate 시험의 별칭 형이다(SubobjectFancySceneComponent 스키마를 복사해 ID·도구
// 이름·버전·migrate만 바꾼다). 저장본 Record는 버전 1이다.
constexpr TypeId MigratingStoredType{0x535741504D494731ull, 1};
constexpr char MigratingToolName[] = "SubobjectClassMigratingPart";
constexpr uint32 StoredRecordVersion = 1;
constexpr uint32 MigratingVersion = 2;
// 지금 버전보다 높은 저장 버전이다.
constexpr uint32 NewerStoredVersion = 3;
// 교체 형 Record 수다(root·part — logic은 다른 형).
constexpr usize FancyRecordCount = 2;
// 진단 기록 칸 수다(한 로드의 선언 subobject 노드 수 이상).
constexpr usize MaxTypeChanges = 4;

// 별칭 등록 방식이다: 표 형을 SubobjectActor 그대로 둘지(교체 없음), SwapActor처럼 바꿀지.
enum class AliasTable : uint8 {
    None,
    Original,
    Replaced
};

// 리플렉션 World 시험 환경이다. alias가 None이 아니면 SwapActor 스키마의 별칭 클래스를 그 표로
// 등록한다(자기 hook 없음 — base SubobjectActor hook만 돈다).
struct SwapWorld {
    SwapWorld(uint64 context, AliasTable alias) noexcept
        : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk() &&
                     RegisterAlias(alias);
        WorldDesc desc;
        desc.name = "SubobjectClass";
        desc.context = {0x53574150ull, context};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~SwapWorld() {
        world.Reset();
        if (storedRegistered) {
            CHECK(types.Unregister(storedToken).IsOk());
        }

        if (aliasRegistered) {
            CHECK(types.Unregister(aliasToken).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    bool RegisterAlias(AliasTable alias) noexcept {
        if (alias == AliasTable::None) {
            return true;
        }

        const TypeSchema& swap = GeneratedType<SubobjectSwapActor>::Schema();
        const TypeSchema& original = GeneratedType<SubobjectActor>::Schema();
        if (swap.subobjects.Size() != DeclaredCount ||
            original.subobjects.Size() != DeclaredCount) {
            return false;
        }

        for (usize index = 0; index < DeclaredCount; ++index) {
            entries[index] = swap.subobjects[index];
            if (alias == AliasTable::Original) {
                entries[index].type = original.subobjects[index].type;
            }
        }

        TypeSchema schema = swap;
        schema.id = AliasActorType;
        schema.toolName = Span<const char>(AliasToolName, sizeof(AliasToolName) - 1);
        schema.subobjects = Span<const SubobjectSchema>(entries, DeclaredCount);
        RuntimeTypeOps ops = GeneratedType<SubobjectSwapActor>::Ops();
        ops.initSubobjectDefaults = nullptr;
        auto token = types.Register(schema, Move(ops));
        if (!token) {
            return false;
        }

        aliasToken = token.Value();
        aliasRegistered = true;
        return true;
    }

    bool Ready() const noexcept {
        return registered && world.Get() != nullptr;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    SubobjectSchema entries[DeclaredCount];
    TypeRegistrationToken aliasToken{};
    bool aliasRegistered = false;
    // 시험이 더 등록한 저장 형(MigratingStoredType)이다 — World를 버린 뒤 별칭보다 먼저 푼다.
    TypeRegistrationToken storedToken{};
    bool storedRegistered = false;
    bool registered = false;
    UniquePtr<World> world;
};

struct DeclaredHandles {
    ObjectHandle root;
    ObjectHandle part;
    ObjectHandle logic;
};

DeclaredHandles HandlesOf(World& world, ObjectHandle actor) noexcept {
    auto read = world.With<SubobjectActor>(actor, [](SubobjectActor& value) noexcept {
        return DeclaredHandles{value.Root(), value.Part(), value.Logic()};
    });
    return read ? read.Value() : DeclaredHandles{};
}

// 그래프 로드 진단 중 SubobjectTypeChanged(표 형·저장 형 쌍)·SubobjectRecordSkipped·UnknownField·
// NewerVersion을 센다.
class LoadDiagnostics final : public FieldCodecHooks {
public:
    Result<void> Report(const FieldDiagnostic& diagnostic) noexcept override {
        if (diagnostic.kind == FieldDiagnosticKind::SubobjectTypeChanged) {
            if (typeChanges < MaxTypeChanges) {
                tables[typeChanges] = diagnostic.objectType;
                stored[typeChanges] = diagnostic.valueType;
            }

            ++typeChanges;
        } else if (diagnostic.kind == FieldDiagnosticKind::SubobjectRecordSkipped) {
            ++recordSkips;
            skippedTable = diagnostic.objectType;
            skippedStored = diagnostic.valueType;
        } else if (diagnostic.kind == FieldDiagnosticKind::UnknownField) {
            ++unknownFields;
        } else if (diagnostic.kind == FieldDiagnosticKind::NewerVersion) {
            ++newerVersions;
        }

        return Result<void>::Success();
    }

    // (표 형, 저장 형) 진단이 있었는지다.
    bool Saw(TypeId table, TypeId from) const noexcept {
        for (usize index = 0; index < typeChanges && index < MaxTypeChanges; ++index) {
            if (tables[index] == table && stored[index] == from) {
                return true;
            }
        }

        return false;
    }

    usize typeChanges = 0;
    usize recordSkips = 0;
    usize unknownFields = 0;
    usize newerVersions = 0;
    TypeId tables[MaxTypeChanges]{};
    TypeId stored[MaxTypeChanges]{};
    TypeId skippedTable{};
    TypeId skippedStored{};
};

// 저장 형 migrate 호출 기록이다(로드 옵션 override는 user로, 형 자신의 migrate는 user가 없어
// 아래 OwnMigrationCalls로 받는다).
struct MigrationCalls {
    usize count = 0;
    TypeId type{};
    uint32 from = 0;
    uint32 to = 0;
};

// 형 자신의 migrate(MigrateStoredPart) 호출 기록이다(RecordMigration은 user 인자가 없다).
MigrationCalls& OwnMigrationCalls() noexcept {
    static MigrationCalls calls;
    return calls;
}

void Note(MigrationCalls& calls, TypeId type, uint32 from, uint32 to) noexcept {
    ++calls.count;
    calls.type = type;
    calls.from = from;
    calls.to = to;
}

// record 사본의 header schema version을 to로 바꾼다(필드는 그대로 — 버전만 올리는 migrate).
Result<Array<uint8>> WithRecordVersion(Allocator& allocator, Span<const uint8> record,
                                       uint32 to) noexcept {
    if (record.Size() < RecordVersionOffset + RecordVersionBytes) {
        return Result<Array<uint8>>::Failure(ErrorCode::CorruptData);
    }

    Array<uint8> copy(allocator);
    if (!copy.TryAppend(record)) {
        return Result<Array<uint8>>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < RecordVersionBytes; ++index) {
        copy[RecordVersionOffset + index] =
            static_cast<uint8>((to >> (index * BitsPerByte)) & ByteMask);
    }

    return Result<Array<uint8>>::Success(Move(copy));
}

// MigratingStoredType 자신의 migrate다(버전만 올린다).
Result<Array<uint8>> MigrateStoredPart(Allocator& allocator, TypeId type, uint32 from, uint32 to,
                                       Span<const uint8> record) noexcept {
    Note(OwnMigrationCalls(), type, from, to);
    return WithRecordVersion(allocator, record, to);
}

// 로드 옵션 override다: 호출을 기록하고 Unsupported로 형 자신의 migrate에 넘긴다.
Result<Array<uint8>> DeferStoredMigration(Allocator&, TypeId type, uint32 from, uint32 to,
                                          Span<const uint8>, void* user) noexcept {
    Note(*static_cast<MigrationCalls*>(user), type, from, to);
    return Result<Array<uint8>>::Failure(ErrorCode::Unsupported);
}

// MigratingStoredType을 등록한다(버전 MigratingVersion, migrate MigrateStoredPart).
Result<TypeRegistrationToken> RegisterMigratingStoredType(TypeRegistry& types) noexcept {
    TypeSchema schema = GeneratedType<SubobjectFancySceneComponent>::Schema();
    schema.id = MigratingStoredType;
    schema.toolName = Span<const char>(MigratingToolName, sizeof(MigratingToolName) - 1);
    schema.version = MigratingVersion;
    RuntimeTypeOps ops = GeneratedType<SubobjectFancySceneComponent>::Ops();
    ops.migrate = &MigrateStoredPart;
    return types.Register(schema, Move(ops));
}

// schema가 선언한 필드 중 실효 도구 이름이 name인 필드의 ID다(없으면 0).
Guid FieldIdNamed(const TypeSchema& schema, StringView name) noexcept {
    for (const FieldSchema& field : schema.fields) {
        const Span<const char> tool = EffectiveToolName(field);
        if (StringView(tool.Data(), tool.Size()) == name) {
            return field.id;
        }
    }

    return Guid{};
}

// 그래프 로드가 파일에서 만난 값 중 shine·setting 필드 값을 센다(차이 저장이 뺀 값을 본다).
class PresentDerivedFields final : public FieldCodecHooks {
public:
    PresentDerivedFields() noexcept
        : shine(FieldIdNamed(GeneratedType<SubobjectFancySceneComponent>::Schema(), "shine")),
          setting(FieldIdNamed(GeneratedType<SubobjectSceneComponent>::Schema(), "setting")) {
    }

    Result<void> NotePresent(const PresentInfo& info) noexcept override {
        if (!info.path.IsEmpty() &&
            (info.path[0].fieldId == shine || info.path[0].fieldId == setting)) {
            ++count;
        }

        return Result<void>::Success();
    }

    bool WantsPresent() const noexcept override {
        return true;
    }

    Guid shine;
    Guid setting;
    usize count = 0;
};

// schema를 header에 쓴 빈 Record에서 schema Guid byte를 읽는다.
bool SchemaBytes(Allocator& allocator, TypeId schema, uint8 (&out)[RecordSchemaBytes]) noexcept {
    RecordBuilder builder(allocator, schema, 1);
    auto built = builder.Build();
    if (!built || built.Value().Size() < RecordSchemaOffset + RecordSchemaBytes) {
        return false;
    }

    for (usize index = 0; index < RecordSchemaBytes; ++index) {
        out[index] = built.Value()[RecordSchemaOffset + index];
    }

    return true;
}

// bytes 안 Record header마다 schema가 from이면 to로 바꾸고 바꾼 수를 돌려준다(graph byte에는
// 검사합이 없다).
usize RewriteRecordSchemas(Array<uint8>& bytes, const uint8 (&from)[RecordSchemaBytes],
                           const uint8 (&to)[RecordSchemaBytes]) noexcept {
    usize rewritten = 0;
    for (usize at = 0; at + RecordSchemaOffset + RecordSchemaBytes <= bytes.Size(); ++at) {
        bool matched = true;
        for (usize index = 0; index < RecordMagicBytes && matched; ++index) {
            matched = bytes[at + index] == static_cast<uint8>(RecordMagic[index]);
        }

        for (usize index = 0; index < RecordSchemaBytes && matched; ++index) {
            matched = bytes[at + RecordSchemaOffset + index] == from[index];
        }

        if (!matched) {
            continue;
        }

        for (usize index = 0; index < RecordSchemaBytes; ++index) {
            bytes[at + RecordSchemaOffset + index] = to[index];
        }

        ++rewritten;
    }

    return rewritten;
}

// bytes 안 Record header마다 schema가 schema면 schema version을 version으로 바꾸고 바꾼 수를
// 돌려준다.
usize RewriteRecordVersions(Array<uint8>& bytes, const uint8 (&schema)[RecordSchemaBytes],
                            uint32 version) noexcept {
    usize rewritten = 0;
    for (usize at = 0; at + RecordVersionOffset + RecordVersionBytes <= bytes.Size(); ++at) {
        bool matched = true;
        for (usize index = 0; index < RecordMagicBytes && matched; ++index) {
            matched = bytes[at + index] == static_cast<uint8>(RecordMagic[index]);
        }

        for (usize index = 0; index < RecordSchemaBytes && matched; ++index) {
            matched = bytes[at + RecordSchemaOffset + index] == schema[index];
        }

        if (!matched) {
            continue;
        }

        for (usize index = 0; index < RecordVersionBytes; ++index) {
            bytes[at + RecordVersionOffset + index] =
                static_cast<uint8>((version >> (index * BitsPerByte)) & ByteMask);
        }

        ++rewritten;
    }

    return rewritten;
}

// 저장본을 그래프로 읽기만 한다(편입하지 않는다 — options의 생성 키는 여기서 채운다). 실패하면 그
// 오류다.
Result<void> TryLoad(World& world, TypeRegistry& types, Allocator& allocator,
                     Span<const uint8> bytes, ObjectGraphLoadOptions options) noexcept {
    auto permit = world.BeginExternalCreation();
    if (!permit) {
        return Result<void>::Failure(permit.Error());
    }

    options.worldOnlyCreationKey = permit.Value().CreationKey();
    Result<void> outcome = Result<void>::Success();
    {
        // 읽은 그래프(성공이면 staged 객체)는 permit을 놓기 전에 버린다.
        auto loaded =
            LoadObjectGraph(allocator, world.Objects(), types, world.Access(), bytes, options);
        if (!loaded) {
            outcome = Result<void>::Failure(loaded.Error());
        }
    }

    permit.Value().Release();
    return outcome;
}

// level을 저장한 그래프 byte다. baseline이 Editor면 차이 저장이다(선언 subobject는 소유 클래스의
// subobject 기본값 레코드 — 교체 형 기본값 — 와 같은 값을 쓰지 않는다).
Result<Array<uint8>> SaveLevel(World& world, Allocator& allocator, ObjectHandle level,
                               GraphBaseline baseline) noexcept {
    ObjectGraphSaveOptions options;
    options.baseline = baseline;
    return SaveObjectGraph(allocator, world.Objects(), world.Access(), level, options);
}

// options에 진단 hook만 둔다.
ObjectGraphLoadOptions WithHooks(FieldCodecHooks* hooks) noexcept {
    ObjectGraphLoadOptions options;
    options.hooks = hooks;
    return options;
}

// 저장본을 레벨 인스턴스로 다시 읽어 편입하고 그 레벨의 첫 Actor를 돌려준다(없으면 null — options의
// 생성 키는 여기서 채운다).
ObjectHandle AdoptFirstActor(World& world, TypeRegistry& types, Allocator& allocator,
                             Span<const uint8> bytes, uint64 instance,
                             ObjectGraphLoadOptions options) noexcept {
    auto permit = world.BeginExternalCreation();
    if (!permit) {
        return {};
    }

    options.worldOnlyCreationKey = permit.Value().CreationKey();
    auto loaded =
        LoadObjectGraph(allocator, world.Objects(), types, world.Access(), bytes, options);
    if (!loaded) {
        CHECK(false);
        return {};
    }

    const ObjectHandle level = loaded.Value().Handle();
    LevelAdoptOptions adopt;
    adopt.levelInstanceGuid = Guid{ReloadInstanceHigh, instance};
    auto adopted = world.AdoptLevel(Move(loaded.Value()), Move(adopt));
    permit.Value().Release();
    if (!adopted) {
        CHECK(false);
        return {};
    }

    auto first = world.With<Level>(level, [](Level& value) noexcept {
        return value.Actors().Size() == 1 ? value.Actors()[0] : ObjectHandle{};
    });
    return first ? first.Value() : ObjectHandle{};
}

} // namespace

// SpawnActor가 교체 형으로 subobject를 만든다: root(Root 항목)·part는 SubobjectFancySceneComponent,
// logic은 SubobjectQuietLogicComponent다. base hook(part.setting = 7) 뒤에 파생 hook의 With<U>가
// 돌아 setting이 70이고 shine이 DefaultShine이다. Spawn Transform은 교체한 root에 걸리고 part는
// root에 붙으며 FinishSpawning 뒤 모두 등록된다.
TEST(SubobjectClass_SpawnUsesReplacementTypes) {
    SwapWorld fixture(1, AliasTable::None);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    SpawnParams params;
    params.hasTransform = true;
    params.transform.translation = Vec3d(30.0, -10.0, 4.0);
    auto actor = world.SpawnActorDeferred<SubobjectSwapActor>(params);
    REQUIRE(actor);
    const DeclaredHandles parts = HandlesOf(world, actor.Value());
    REQUIRE(!parts.root.IsNull() && !parts.part.IsNull() && !parts.logic.IsNull());

    auto part = world.With<SubobjectFancySceneComponent>(
        parts.part, [&](SubobjectFancySceneComponent& value) noexcept {
            return value.setting ==
                       SubobjectActor::DefaultPartSetting * SubobjectSwapActor::SettingScale &&
                   value.shine == SubobjectSwapActor::DefaultShine && value.Parent() == parts.root;
        });
    CHECK(part && part.Value());
    auto root = world.With<SubobjectFancySceneComponent>(
        parts.root, [](SubobjectFancySceneComponent& value) noexcept {
            return value.shine == SubobjectSwapActor::DefaultShine;
        });
    CHECK(root && root.Value());
    CHECK(world.Resolve<SubobjectQuietLogicComponent>(parts.logic));
    auto listed = world.With<Actor>(actor.Value(), [&](Actor& value) noexcept {
        const Span<const ObjectHandle> components = value.Components();
        return components.Size() == DeclaredCount && components[0] == parts.root &&
               components[1] == parts.part && components[2] == parts.logic &&
               value.RootComponent() == parts.root;
    });
    CHECK(listed && listed.Value());

    REQUIRE(world.FinishSpawning(actor.Value()));
    for (const ObjectHandle handle : {parts.root, parts.part, parts.logic}) {
        auto registered = world.With<Component>(
            handle, [](Component& value) noexcept { return value.IsRegistered(); });
        CHECK(registered && registered.Value());
    }

    // Spawn Transform은 FinishSpawning이 교체한 root에 건다.
    auto placed = world.With<SubobjectFancySceneComponent>(
        parts.root, [](SubobjectFancySceneComponent& value) noexcept {
            const Vec3d at = value.RelativeTransform().translation;
            return at.x == 30.0 && at.y == -10.0 && at.z == 4.0;
        });
    CHECK(placed && placed.Value());
    REQUIRE(world.Shutdown());
}

// 교체하지 않은 클래스의 With<U>는 InvalidArgument다: instancing 모드(SpawnActor 실패 — 객체가 남지
// 않는다)와 기록 모드(subobject 기본값 레코드 실패) 둘 다.
TEST(SubobjectClass_WithDerivedFailsWithoutReplacement) {
    SwapWorld fixture(2, AliasTable::None);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    // 트랜잭션 되돌리기는 DefaultSubobject_SpawnFailureRollsBackEverything이 본다(같은 경로).
    auto actor = world.SpawnActor<SubobjectUnswappedActor>();
    CHECK(!actor && actor.Error() == ErrorCode::InvalidArgument);

    auto lease = fixture.types.Acquire(GeneratedType<SubobjectUnswappedActor>::Id());
    REQUIRE(lease);
    auto records = AcquireSubobjectDefaults(lease.Value(), fixture.allocator);
    CHECK(!records && records.Error() == ErrorCode::InvalidArgument);
    // 교체한 클래스의 기록 모드 레코드는 만들어진다(파생 hook 포함).
    auto swapLease = fixture.types.Acquire(GeneratedType<SubobjectSwapActor>::Id());
    REQUIRE(swapLease);
    auto swapRecords = AcquireSubobjectDefaults(swapLease.Value(), fixture.allocator);
    CHECK(swapRecords && swapRecords.Value().Size() == DeclaredCount);
    REQUIRE(world.Shutdown());
}

// World가 교체한 subobject를 파괴하면 소유 필드(선언 T 필드)를 비운다.
TEST(SubobjectClass_DestroyClearsReplacedField) {
    SwapWorld fixture(3, AliasTable::None);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActor<SubobjectSwapActor>();
    REQUIRE(actor);
    const DeclaredHandles parts = HandlesOf(world, actor.Value());
    REQUIRE(world.DestroyComponent(parts.part));
    REQUIRE(world.Tick(1.0 / 60.0));
    const DeclaredHandles after = HandlesOf(world, actor.Value());
    CHECK(after.part.IsNull());
    CHECK(after.root == parts.root && after.logic == parts.logic);
    REQUIRE(world.Shutdown());
}

// 레벨 저장·로드가 교체 형과 파생 필드 값을 잇는다(전부 저장·차이 저장 둘 다): 본문 값 part.shine과
// 기본값(파생 hook)인 root.shine·part.setting이 그대로다. 차이 저장은 기록 모드 subobject 기본값
// 레코드(교체 형 + 파생 hook의 With<U>)와 같은 값을 쓰지 않으므로 파일의 shine·setting 값은
// part.shine 하나다(전부 저장은 root·part의 shine·setting 넷).
TEST(SubobjectClass_LevelRoundTripKeepsTypeAndDerivedValues) {
    SwapWorld fixture(4, AliasTable::None);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    uint64 instance = 0;
    for (const GraphBaseline baseline : SaveBaselines) {
        auto source = world.CreateLevel(baseline == GraphBaseline::None ? "Full" : "Diff");
        REQUIRE(source);
        SpawnParams params;
        params.level = source.Value();
        auto original = world.SpawnActor<SubobjectSwapActor>(params);
        REQUIRE(original);
        const DeclaredHandles authored = HandlesOf(world, original.Value());
        REQUIRE(world.With<SubobjectFancySceneComponent>(
            authored.part,
            [](SubobjectFancySceneComponent& value) noexcept { value.shine = AuthoredShine; }));

        auto bytes = SaveLevel(world, fixture.allocator, source.Value(), baseline);
        REQUIRE(bytes);
        PresentDerivedFields present;
        REQUIRE(present.shine != Guid{} && present.setting != Guid{});
        const ObjectHandle actor =
            AdoptFirstActor(world, fixture.types, fixture.allocator, bytes.Value().View(),
                            ++instance, WithHooks(&present));
        REQUIRE(!actor.IsNull() && actor != original.Value());
        CHECK(present.count == (baseline == GraphBaseline::None ? 4u : 1u));
        const DeclaredHandles parts = HandlesOf(world, actor);
        auto part = world.With<SubobjectFancySceneComponent>(
            parts.part, [&](SubobjectFancySceneComponent& value) noexcept {
                return value.shine == AuthoredShine &&
                       value.setting ==
                           SubobjectActor::DefaultPartSetting * SubobjectSwapActor::SettingScale &&
                       value.Parent() == parts.root;
            });
        CHECK(part && part.Value());
        auto root = world.With<SubobjectFancySceneComponent>(
            parts.root, [](SubobjectFancySceneComponent& value) noexcept {
                return value.shine == SubobjectSwapActor::DefaultShine;
            });
        CHECK(root && root.Value());
        CHECK(world.Resolve<SubobjectQuietLogicComponent>(parts.logic));
    }

    REQUIRE(world.Shutdown());
}

// 교체를 바꾼 뒤 옛 저장본(표 형이 이긴다 — 16.40.5): 교체 없이 저장한 본문을 교체한 클래스로 열면
// 교체 형으로 생기고 파생 필드는 생성자 값이다. 교체한 채 파생 필드 값을 저장한 본문을 교체 없는
// 클래스로 열면 선언 형으로 생기고 모르는 필드(shine)는 건너뛴다 — 전부 저장은 root·part 둘,
// 차이 저장은 기본값과 다른 part 하나다(root.shine은 교체 형 기본값이라 빠진다). 두 방향 모두 바뀐
// 노드마다 SubobjectTypeChanged(표 형, 저장 형)를 낸다.
TEST(SubobjectClass_OldDataOpensAfterReplacementChange) {
    SwapWorld plain(5, AliasTable::Original);
    SwapWorld swapped(6, AliasTable::Replaced);
    REQUIRE(plain.Ready() && swapped.Ready());
    World& plainWorld = *plain.world;
    World& swappedWorld = *swapped.world;
    REQUIRE(plainWorld.Initialize());
    REQUIRE(swappedWorld.Initialize());

    // 교체 없이 저장 → 교체한 클래스로 연다.
    auto plainLevel = plainWorld.CreateLevel("Plain");
    REQUIRE(plainLevel);
    SpawnParams plainParams;
    plainParams.level = plainLevel.Value();
    auto plainActor = plainWorld.SpawnActor(AliasActorType, plainParams);
    REQUIRE(plainActor);
    CHECK(!plainWorld.Resolve<SubobjectFancySceneComponent>(
        HandlesOf(plainWorld, plainActor.Value()).part));
    auto plainBytes =
        SaveLevel(plainWorld, plain.allocator, plainLevel.Value(), GraphBaseline::None);
    REQUIRE(plainBytes);
    LoadDiagnostics added;
    const ObjectHandle opened = AdoptFirstActor(swappedWorld, swapped.types, swapped.allocator,
                                                plainBytes.Value().View(), 1, WithHooks(&added));
    REQUIRE(!opened.IsNull());
    CHECK(added.typeChanges == DeclaredCount);
    CHECK(added.unknownFields == 0);
    CHECK(added.Saw(GeneratedType<SubobjectFancySceneComponent>::Id(),
                    GeneratedType<SubobjectSceneComponent>::Id()));
    CHECK(added.Saw(GeneratedType<SubobjectQuietLogicComponent>::Id(),
                    GeneratedType<SubobjectLogicComponent>::Id()));
    const DeclaredHandles openedParts = HandlesOf(swappedWorld, opened);
    auto openedPart = swappedWorld.With<SubobjectFancySceneComponent>(
        openedParts.part, [](SubobjectFancySceneComponent& value) noexcept {
            return value.shine == 0 && value.setting == SubobjectActor::DefaultPartSetting;
        });
    CHECK(openedPart && openedPart.Value());
    CHECK(swappedWorld.Resolve<SubobjectQuietLogicComponent>(openedParts.logic));

    // 교체한 채 파생 필드 값을 저장 → 교체 없는 클래스로 연다.
    uint64 instance = 1;
    for (const GraphBaseline baseline : SaveBaselines) {
        auto swappedLevel =
            swappedWorld.CreateLevel(baseline == GraphBaseline::None ? "Full" : "Diff");
        REQUIRE(swappedLevel);
        SpawnParams swappedParams;
        swappedParams.level = swappedLevel.Value();
        auto swappedActor = swappedWorld.SpawnActor(AliasActorType, swappedParams);
        REQUIRE(swappedActor);
        REQUIRE(swappedWorld.With<SubobjectFancySceneComponent>(
            HandlesOf(swappedWorld, swappedActor.Value()).part,
            [](SubobjectFancySceneComponent& value) noexcept { value.shine = AuthoredShine; }));
        auto swappedBytes =
            SaveLevel(swappedWorld, swapped.allocator, swappedLevel.Value(), baseline);
        REQUIRE(swappedBytes);
        LoadDiagnostics removed;
        const ObjectHandle reverted =
            AdoptFirstActor(plainWorld, plain.types, plain.allocator, swappedBytes.Value().View(),
                            ++instance, WithHooks(&removed));
        REQUIRE(!reverted.IsNull());
        CHECK(removed.typeChanges == DeclaredCount);
        CHECK(removed.unknownFields == (baseline == GraphBaseline::None ? 2u : 1u));
        CHECK(removed.Saw(GeneratedType<SubobjectSceneComponent>::Id(),
                          GeneratedType<SubobjectFancySceneComponent>::Id()));
        CHECK(removed.Saw(GeneratedType<SubobjectLogicComponent>::Id(),
                          GeneratedType<SubobjectQuietLogicComponent>::Id()));
        const DeclaredHandles revertedParts = HandlesOf(plainWorld, reverted);
        CHECK(!plainWorld.Resolve<SubobjectFancySceneComponent>(revertedParts.part));
        auto revertedPart = plainWorld.With<SubobjectSceneComponent>(
            revertedParts.part, [](SubobjectSceneComponent& value) noexcept {
                return value.setting == SubobjectActor::DefaultPartSetting;
            });
        CHECK(revertedPart && revertedPart.Value());
        CHECK(!plainWorld.Resolve<SubobjectQuietLogicComponent>(revertedParts.logic));
        CHECK(plainWorld.Resolve<SubobjectLogicComponent>(revertedParts.logic));
    }

    REQUIRE(swappedWorld.Shutdown());
    REQUIRE(plainWorld.Shutdown());
}

namespace {

// SwapActor 하나(part.shine = AuthoredShine)를 둔 레벨을 전부 저장한 byte다.
Result<Array<uint8>> SaveAuthoredSwapLevel(World& world, Allocator& allocator,
                                           const char* name) noexcept {
    auto level = world.CreateLevel(name);
    if (!level) {
        return Result<Array<uint8>>::Failure(level.Error());
    }

    SpawnParams params;
    params.level = level.Value();
    auto actor = world.SpawnActor<SubobjectSwapActor>(params);
    if (!actor) {
        return Result<Array<uint8>>::Failure(actor.Error());
    }

    auto authored = world.With<SubobjectFancySceneComponent>(
        HandlesOf(world, actor.Value()).part,
        [](SubobjectFancySceneComponent& value) noexcept { value.shine = AuthoredShine; });
    if (!authored) {
        return Result<Array<uint8>>::Failure(authored.Error());
    }

    return SaveLevel(world, allocator, level.Value(), GraphBaseline::None);
}

// actor의 part가 교체 형이고 shine이 shine인지다.
bool PartShineIs(World& world, ObjectHandle actor, int32 shine) noexcept {
    auto part = world.With<SubobjectFancySceneComponent>(
        HandlesOf(world, actor).part,
        [&](SubobjectFancySceneComponent& value) noexcept { return value.shine == shine; });
    return part && part.Value();
}

} // namespace

// 선언 subobject Record의 저장 형 규칙(16.40.5 개정 174 — 교체 형 header를 바꾼 저장본으로 본다):
// 미등록이면 NotFound다. 모르는 노드 타입 건너뛰기 로드는 그 Record를 적용하지 않고(part.shine이
// 본문 값이 아니라 기본값) 노드마다 SubobjectRecordSkipped(표 형, 저장 형)를 낸다. 클래스가 아닌
// 형(리플렉션 struct)이면 CorruptData다. 소유 필드 선언 형의 파생이 아닌 등록 클래스(root·part 필드
// 형 SubobjectSceneComponent에 SubobjectQuietLogicComponent)여도 필드를 ID로 읽는다.
TEST(SubobjectClass_StoredTypeRegistrationRules) {
    SwapWorld fixture(7, AliasTable::None);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto bytes = SaveAuthoredSwapLevel(world, fixture.allocator, "Stored");
    REQUIRE(bytes);

    uint8 fancy[RecordSchemaBytes]{};
    uint8 quiet[RecordSchemaBytes]{};
    uint8 unknown[RecordSchemaBytes]{};
    uint8 entry[RecordSchemaBytes]{};
    const TypeId fancyType = GeneratedType<SubobjectFancySceneComponent>::Id();
    const TypeId quietType = GeneratedType<SubobjectQuietLogicComponent>::Id();
    REQUIRE(SchemaBytes(fixture.allocator, fancyType, fancy));
    REQUIRE(SchemaBytes(fixture.allocator, quietType, quiet));
    REQUIRE(SchemaBytes(fixture.allocator, UnknownStoredType, unknown));
    REQUIRE(SchemaBytes(fixture.allocator, GeneratedType<world_fixture::AssetReferenceEntry>::Id(),
                        entry));
    // 손대지 않은 저장본은 열린다(대조).
    CHECK(TryLoad(world, fixture.types, fixture.allocator, bytes.Value().View(), {}));

    Array<uint8> unregistered(fixture.allocator);
    REQUIRE(unregistered.TryAppend(bytes.Value().View()));
    REQUIRE(RewriteRecordSchemas(unregistered, fancy, unknown) == FancyRecordCount);
    auto missing = TryLoad(world, fixture.types, fixture.allocator, unregistered.View(), {});
    CHECK(!missing && missing.Error() == ErrorCode::NotFound);

    LoadDiagnostics skipped;
    ObjectGraphLoadOptions skipping = WithHooks(&skipped);
    skipping.skipUnknownNodeTypes = true;
    const ObjectHandle defaulted =
        AdoptFirstActor(world, fixture.types, fixture.allocator, unregistered.View(), 1, skipping);
    REQUIRE(!defaulted.IsNull());
    CHECK(skipped.recordSkips == FancyRecordCount);
    CHECK(skipped.skippedTable == fancyType && skipped.skippedStored == UnknownStoredType);
    CHECK(skipped.typeChanges == 0);
    CHECK(PartShineIs(world, defaulted, SubobjectSwapActor::DefaultShine));
    CHECK(world.Resolve<SubobjectQuietLogicComponent>(HandlesOf(world, defaulted).logic));

    Array<uint8> structured(fixture.allocator);
    REQUIRE(structured.TryAppend(bytes.Value().View()));
    REQUIRE(RewriteRecordSchemas(structured, fancy, entry) == FancyRecordCount);
    auto notClass = TryLoad(world, fixture.types, fixture.allocator, structured.View(), {});
    CHECK(!notClass && notClass.Error() == ErrorCode::CorruptData);

    Array<uint8> unrelated(fixture.allocator);
    REQUIRE(unrelated.TryAppend(bytes.Value().View()));
    REQUIRE(RewriteRecordSchemas(unrelated, fancy, quiet) == FancyRecordCount);
    LoadDiagnostics foreign;
    const ObjectHandle read = AdoptFirstActor(world, fixture.types, fixture.allocator,
                                              unrelated.View(), 2, WithHooks(&foreign));
    REQUIRE(!read.IsNull());
    CHECK(foreign.typeChanges == FancyRecordCount && foreign.Saw(fancyType, quietType));
    CHECK(foreign.unknownFields == 0);
    CHECK(PartShineIs(world, read, AuthoredShine));
    REQUIRE(world.Shutdown());
}

// 저장 형 Record가 그 형의 옛 버전이면 버전·migrate는 저장 형 기준이다(16.40.5): 로드 옵션
// override가 먼저 저장 형 TypeId·(저장 버전 → 저장 형 지금 버전)으로 불리고, Unsupported면 저장 형
// 자신의 migrate가 같은 인자로 불린다. 그 결과를 저장 형 지금 버전으로 다시 연 뒤 필드를 ID로 표
// 형에 읽는다(part.shine 본문 값). 표 형(SubobjectFancySceneComponent)의 버전은 판정에 쓰지 않는다.
TEST(SubobjectClass_StoredTypeVersionDrivesMigration) {
    SwapWorld fixture(8, AliasTable::None);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto token = RegisterMigratingStoredType(fixture.types);
    REQUIRE(token);
    fixture.storedToken = token.Value();
    fixture.storedRegistered = true;
    REQUIRE(GeneratedType<SubobjectFancySceneComponent>::Schema().version == StoredRecordVersion);
    auto bytes = SaveAuthoredSwapLevel(world, fixture.allocator, "Migrating");
    REQUIRE(bytes);

    uint8 fancy[RecordSchemaBytes]{};
    uint8 migrating[RecordSchemaBytes]{};
    const TypeId fancyType = GeneratedType<SubobjectFancySceneComponent>::Id();
    REQUIRE(SchemaBytes(fixture.allocator, fancyType, fancy));
    REQUIRE(SchemaBytes(fixture.allocator, MigratingStoredType, migrating));
    Array<uint8> older(fixture.allocator);
    REQUIRE(older.TryAppend(bytes.Value().View()));
    REQUIRE(RewriteRecordSchemas(older, fancy, migrating) == FancyRecordCount);

    // 로드 옵션 override는 기록만 하고 Unsupported로 넘긴다 — 저장 형 자신의 migrate가 올린다.
    MigrationCalls overrides;
    const MigrationCalls ownBefore = OwnMigrationCalls();
    LoadDiagnostics diagnostics;
    ObjectGraphLoadOptions options = WithHooks(&diagnostics);
    options.migrate = &DeferStoredMigration;
    options.migrationUser = &overrides;
    const ObjectHandle actor =
        AdoptFirstActor(world, fixture.types, fixture.allocator, older.View(), 1, options);
    REQUIRE(!actor.IsNull());
    CHECK(overrides.count == FancyRecordCount);
    CHECK(overrides.type == MigratingStoredType && overrides.from == StoredRecordVersion &&
          overrides.to == MigratingVersion);
    const MigrationCalls own = OwnMigrationCalls();
    CHECK(own.count == ownBefore.count + FancyRecordCount);
    CHECK(own.type == MigratingStoredType && own.from == StoredRecordVersion &&
          own.to == MigratingVersion);
    CHECK(diagnostics.typeChanges == FancyRecordCount &&
          diagnostics.Saw(fancyType, MigratingStoredType));
    CHECK(diagnostics.unknownFields == 0);
    CHECK(PartShineIs(world, actor, AuthoredShine));
    REQUIRE(world.Shutdown());
}

// 저장 형 Record 버전이 저장 형 지금 버전보다 높으면 더 높은 버전 정책을 따른다(16.40.5): 기본은
// Unsupported이고 migrate를 부르지 않는다. LoadNewerSkippingUnknown이면 노드마다 NewerVersion을
// 내고 필드를 ID로 표 형에 읽는다.
TEST(SubobjectClass_NewerStoredTypeVersionFollowsPolicy) {
    SwapWorld fixture(9, AliasTable::None);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto token = RegisterMigratingStoredType(fixture.types);
    REQUIRE(token);
    fixture.storedToken = token.Value();
    fixture.storedRegistered = true;
    auto bytes = SaveAuthoredSwapLevel(world, fixture.allocator, "Newer");
    REQUIRE(bytes);

    uint8 fancy[RecordSchemaBytes]{};
    uint8 migrating[RecordSchemaBytes]{};
    const TypeId fancyType = GeneratedType<SubobjectFancySceneComponent>::Id();
    REQUIRE(SchemaBytes(fixture.allocator, fancyType, fancy));
    REQUIRE(SchemaBytes(fixture.allocator, MigratingStoredType, migrating));
    Array<uint8> newer(fixture.allocator);
    REQUIRE(newer.TryAppend(bytes.Value().View()));
    REQUIRE(RewriteRecordSchemas(newer, fancy, migrating) == FancyRecordCount);
    REQUIRE(RewriteRecordVersions(newer, migrating, NewerStoredVersion) == FancyRecordCount);

    const MigrationCalls ownBefore = OwnMigrationCalls();
    auto rejected = TryLoad(world, fixture.types, fixture.allocator, newer.View(), {});
    CHECK(!rejected && rejected.Error() == ErrorCode::Unsupported);

    LoadDiagnostics diagnostics;
    ObjectGraphLoadOptions options = WithHooks(&diagnostics);
    options.policy.newerVersion = NewerVersionPolicy::LoadNewerSkippingUnknown;
    const ObjectHandle actor =
        AdoptFirstActor(world, fixture.types, fixture.allocator, newer.View(), 1, options);
    REQUIRE(!actor.IsNull());
    CHECK(diagnostics.newerVersions == FancyRecordCount);
    CHECK(diagnostics.typeChanges == FancyRecordCount);
    CHECK(OwnMigrationCalls().count == ownBefore.count);
    CHECK(PartShineIs(world, actor, AuthoredShine));
    REQUIRE(world.Shutdown());
}

} // namespace rocks::test::world_subobject_class_tests_file
