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
#include <WorldTestFixtures/SubobjectFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 상속 subobject 형 교체(SubobjectClass — Docs/Design/Prefab 16.40절 PF1f2)의 World 시험이다:
// SpawnActor가 펼친 표의 교체 형으로 subobject를 만들고(Root 항목 포함 — Spawn Transform·부착·
// 등록), base hook 뒤에 파생 hook의 With<U>가 돌며, 교체하지 않은 클래스의 With<U>는
// InvalidArgument(instancing·기록 두 모드)다. 파괴 시 교체 항목 필드를 비우고, 레벨 저장·로드가
// 형과 파생 필드 값을 잇는다. 교체를 더하거나 뺀 뒤 옛 저장본도 열린다(표 형이 이긴다 — 진단
// SubobjectTypeChanged, 빠진 파생 필드는 모르는 필드 규칙). 저장 형이 미등록이면 NotFound, 소유
// 필드 형의 파생이 아니면 CorruptData다.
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
// 저장 형을 등록되지 않은 형으로 바꾸는 시험의 형 ID다.
constexpr TypeId UnknownStoredType{0x5357415055534B31ull, 1};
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

// 그래프 로드 진단 중 SubobjectTypeChanged(표 형·저장 형 쌍)와 UnknownField를 센다.
class LoadDiagnostics final : public FieldCodecHooks {
public:
    Result<void> Report(const FieldDiagnostic& diagnostic) noexcept override {
        if (diagnostic.kind == FieldDiagnosticKind::SubobjectTypeChanged) {
            if (typeChanges < MaxTypeChanges) {
                tables[typeChanges] = diagnostic.objectType;
                stored[typeChanges] = diagnostic.valueType;
            }

            ++typeChanges;
        } else if (diagnostic.kind == FieldDiagnosticKind::UnknownField) {
            ++unknownFields;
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
    usize unknownFields = 0;
    TypeId tables[MaxTypeChanges]{};
    TypeId stored[MaxTypeChanges]{};
};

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

// 저장본을 그래프로 읽기만 한다(편입하지 않는다). 실패하면 그 오류다.
Result<void> TryLoad(World& world, TypeRegistry& types, Allocator& allocator,
                     Span<const uint8> bytes) noexcept {
    auto permit = world.BeginExternalCreation();
    if (!permit) {
        return Result<void>::Failure(permit.Error());
    }

    ObjectGraphLoadOptions options;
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

// 저장본을 레벨 인스턴스로 다시 읽어 편입하고 그 레벨의 첫 Actor를 돌려준다(없으면 null).
ObjectHandle AdoptFirstActor(World& world, TypeRegistry& types, Allocator& allocator,
                             Span<const uint8> bytes, uint64 instance,
                             FieldCodecHooks* hooks) noexcept {
    auto permit = world.BeginExternalCreation();
    if (!permit) {
        return {};
    }

    ObjectGraphLoadOptions options;
    options.worldOnlyCreationKey = permit.Value().CreationKey();
    options.hooks = hooks;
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
        const ObjectHandle actor = AdoptFirstActor(world, fixture.types, fixture.allocator,
                                                   bytes.Value().View(), ++instance, &present);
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
                                                plainBytes.Value().View(), 1, &added);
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
                            ++instance, &removed);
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

// 선언 subobject Record의 저장 형은 대상 TypeRegistry에 등록돼 있어야 하고(아니면 NotFound) 소유
// 필드 선언 형의 파생이어야 한다(아니면 CorruptData — root·part 필드 형 SubobjectSceneComponent에
// SubobjectQuietLogicComponent Record). 교체 형 header를 바꾼 저장본으로 본다.
TEST(SubobjectClass_StoredTypeMustBeRegisteredAndDerived) {
    SwapWorld fixture(7, AliasTable::None);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto level = world.CreateLevel("Stored");
    REQUIRE(level);
    SpawnParams params;
    params.level = level.Value();
    REQUIRE(world.SpawnActor<SubobjectSwapActor>(params));
    auto bytes = SaveLevel(world, fixture.allocator, level.Value(), GraphBaseline::None);
    REQUIRE(bytes);

    uint8 fancy[RecordSchemaBytes]{};
    uint8 quiet[RecordSchemaBytes]{};
    uint8 unknown[RecordSchemaBytes]{};
    REQUIRE(
        SchemaBytes(fixture.allocator, GeneratedType<SubobjectFancySceneComponent>::Id(), fancy));
    REQUIRE(
        SchemaBytes(fixture.allocator, GeneratedType<SubobjectQuietLogicComponent>::Id(), quiet));
    REQUIRE(SchemaBytes(fixture.allocator, UnknownStoredType, unknown));
    // 손대지 않은 저장본은 열린다(대조).
    CHECK(TryLoad(world, fixture.types, fixture.allocator, bytes.Value().View()));

    Array<uint8> unregistered(fixture.allocator);
    REQUIRE(unregistered.TryAppend(bytes.Value().View()));
    // root·part 두 Record header다.
    REQUIRE(RewriteRecordSchemas(unregistered, fancy, unknown) == 2);
    auto missing = TryLoad(world, fixture.types, fixture.allocator, unregistered.View());
    CHECK(!missing && missing.Error() == ErrorCode::NotFound);

    Array<uint8> unrelated(fixture.allocator);
    REQUIRE(unrelated.TryAppend(bytes.Value().View()));
    REQUIRE(RewriteRecordSchemas(unrelated, fancy, quiet) == 2);
    auto foreign = TryLoad(world, fixture.types, fixture.allocator, unrelated.View());
    CHECK(!foreign && foreign.Error() == ErrorCode::CorruptData);
    REQUIRE(world.Shutdown());
}

} // namespace rocks::test::world_subobject_class_tests_file
