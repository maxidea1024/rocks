#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ConstructionContext.h>
#include <Object/PropertyPath.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Platform/Fatal.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/LevelExpandedReference.generated.h>
#include <World/LevelSaveChecks.h>
#include <World/LevelStrip.h>
#include <World/Private/LevelGraphTestAccess.h>
#include <World/World.h>
#include <World/WorldCreationPermit.h>
#include <WorldTestFixtures/EditorOnlyFixture.generated.h>
#include <WorldTestFixtures/ExpandedReferenceFixture.generated.h>
#include <WorldTestFixtures/SubobjectFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 펼친 노드 참조 행 시험이다(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.8절 PF5f1): 저장 검증의 행
// 만들기(자리·대상·editorOnly·담을 수 없는 자리),
// World::ApplyLevelExpandedReferences(되살리기·고아· 레벨 인스턴스 지역 값·남의 Level), 쿠킹
// Strip의 행 고치기.
using namespace rocks;
using test::NFailAllocator;
using world_fixture::EditorMarkerActor;
using world_fixture::EditorMarkerComponent;
using world_fixture::ExpandedReferenceProbe;
using world_fixture::SubobjectActor;
namespace world_expanded_reference_tests_file {

namespace {

// 펼친 Actor의 저장 값 entityGuid다(묶음 편입 — World 안 Entity ID와 같다).
constexpr Guid ExpandedEntity{0x5EF1ull, 1};
// 어느 Actor도 갖지 않은 entity다(고아 시험).
constexpr Guid MissingEntity{0x5EF1ull, 99};
// 레벨 인스턴스 편입 Guid다.
constexpr Guid LevelInstance{0x5EF1ull, 0x1A57};
// 스키마에 없는 필드 ID다(잘못된 경로 시험).
constexpr Guid UnknownField{0x5EF1ull, 0xBAD};

// 값을 돌려주는 도우미 안의 전제다(REQUIRE는 void 함수에서만 쓴다 — 실패하면 시험 중단).
void Must(bool condition, const char* what) noexcept {
    if (!condition) {
        platform::Fatal(what);
    }
}

struct ReferenceWorld {
    explicit ReferenceWorld(WorldKind kind) noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "ExpandedReference";
        desc.context = {0x45585052ull, static_cast<uint64>(kind)};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = kind;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~ReferenceWorld() {
        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    bool Ready() noexcept {
        return registered && world.Get() != nullptr && world->Initialize().IsOk();
    }

    // SubobjectActor 하나(선언 subobject 포함)를 바깥 생성 허가로 만들어 entity로 묶음
    // 편입한다(펼친 Actor — spawnedActors).
    ObjectHandle Expand(Guid entity) noexcept {
        auto permit = world->BeginExternalCreation();
        if (!permit) {
            return {};
        }

        auto context = permit.Value().CreateContext(allocator);
        if (!context) {
            return {};
        }

        auto actor = context.Value()->Create<Actor>(ObjectTypeIdOf<SubobjectActor>());
        if (!actor) {
            return {};
        }

        ObjectHandle subobjects[MaxClassSubobjects];
        if (!context.Value()->CreateDeclaredSubobjects(
                actor.Value(), Span<ObjectHandle>(subobjects, MaxClassSubobjects))) {
            return {};
        }

        RootRef<Object> held[1];
        const ObjectHandle roots[] = {actor.Value()};
        if (!context.Value()->Commit(Span<const ObjectHandle>(roots, 1),
                                     Span<RootRef<Object>>(held, 1))) {
            return {};
        }

        const ObjectHandle expanded = held[0].Handle();
        const Guid ids[] = {entity};
        ActorAdoptGroup group;
        group.actorCount = 1;
        const ActorAdoptGroup groups[] = {group};
        ActorAdoptOptions options;
        options.entityIds = ids;
        options.groups = groups;
        return world->AdoptActors(held, options) ? expanded : ObjectHandle{};
    }

    ObjectHandle PartOf(ObjectHandle actor) noexcept {
        auto part = world->With<SubobjectActor>(
            actor, [](SubobjectActor& value) noexcept { return value.Part(); });
        return part ? part.Value() : ObjectHandle{};
    }

    // level에 Actor 하나와 그 probe Component를 둔다.
    ObjectHandle SpawnProbe(ObjectHandle level) noexcept {
        SpawnParams params;
        params.level = level;
        auto holder = world->SpawnActor<Actor>(params);
        if (!holder) {
            return {};
        }

        auto probe = world->AddComponent<ExpandedReferenceProbe>(holder.Value());
        return probe ? probe.Value() : ObjectHandle{};
    }

    // root에서 저장한 그래프를 이 World registry로 다시 읽는다(편입 전 — 장부 밖).
    Result<RootRef<Object>> SaveAndReload(ObjectHandle root) noexcept {
        auto bytes = SaveObjectGraph(allocator, world->Objects(), world->Access(), root);
        if (!bytes) {
            return Result<RootRef<Object>>::Failure(bytes.Error());
        }

        auto permit = world->BeginExternalCreation();
        if (!permit) {
            return Result<RootRef<Object>>::Failure(permit.Error());
        }

        ObjectGraphLoadOptions options;
        options.worldOnlyCreationKey = permit.Value().CreationKey();
        return LoadObjectGraph(allocator, world->Objects(), types, world->Access(),
                               bytes.Value().View(), options);
    }

    // probe 타입 경로 text의 행이다(대상 entity·subPath).
    LevelExpandedReference Row(ObjectHandle referrer, const char* path, Guid entity,
                               StringView subPath) noexcept {
        LevelExpandedReference row(allocator);
        row.referrer = WeakObjectRef<Object>(referrer);
        row.target.entity = entity;
        Must(row.target.subPath.TryAssign(subPath).IsOk(), "row subPath");
        auto lease = types.Acquire(ObjectTypeIdOf<ExpandedReferenceProbe>());
        Must(lease.IsOk(), "probe type");
        PropertyPathBuffer parsed;
        Must(ParsePropertyPath(lease.Value(), StringView(path), parsed).IsOk(), "row path");
        for (const PathStep& step : parsed.View().steps) {
            LevelExpandedReferenceStep saved;
            saved.field = step.fieldId;
            saved.index = step.index;
            saved.indexed = step.selector == PathSelector::Index;
            Must(row.path.TryPushBack(saved).IsOk(), "row step");
        }

        return row;
    }

    // probe의 path text 자리 weak 값이다.
    ObjectHandle ReadWeak(ObjectHandle probe, const char* path) noexcept {
        auto lease = types.Acquire(ObjectTypeIdOf<ExpandedReferenceProbe>());
        Must(lease.IsOk(), "probe type");
        PropertyPathBuffer parsed;
        Must(ParsePropertyPath(lease.Value(), StringView(path), parsed).IsOk(), "read path");
        FieldValue value(allocator);
        Must(PathRead(world->Objects(), world->Access(), probe, parsed.View(), value).IsOk(),
             "weak read");
        return value.reference;
    }

    // row의 경로로 referrer를 읽은 값이다(행이 다시 가리키는 자리인지).
    ObjectHandle ReadRow(const LevelExpandedReference& row) noexcept {
        PathStep steps[MaxPropertyPathSteps];
        Must(row.path.Size() <= MaxPropertyPathSteps, "row path length");
        for (usize index = 0; index < row.path.Size(); ++index) {
            steps[index].fieldId = row.path[index].field;
            steps[index].index = row.path[index].index;
            steps[index].selector =
                row.path[index].indexed ? PathSelector::Index : PathSelector::None;
        }

        FieldValue value(allocator);
        Must(PathRead(world->Objects(), world->Access(), row.referrer.Handle(),
                      PropertyPath{Span<const PathStep>(steps, row.path.Size())}, value)
                 .IsOk(),
             "row read");
        return value.reference;
    }

    usize RowCount(ObjectHandle level) noexcept {
        auto count = world->With<Level>(
            level, [](Level& value) noexcept { return value.ExpandedReferences().Size(); });
        Must(count.IsOk(), "row count");
        return count.Value();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    bool registered = false;
    UniquePtr<World> world;
};

bool SameText(const String& text, StringView expected) noexcept {
    return StringView(text.View()) == expected;
}

} // namespace

// 저장 검증이 펼친 Actor·그 Component를 가리키는 weak마다 행을 훑기 순서로 만든다: 최상위 필드·
// ReadOnly 자리·배열 원소·struct 멤버·EditorOnly 필드(editorOnly 행). 행의 경로는 같은 대상을 다시
// 읽고 대상은 지역 entityGuid와 이름 사슬이다. EditorOnly 클래스 대상은 editorOnly 행이다. Map 값
// 자리는 행이 없고 ExpandedPrefabReference다. 행 인자가 없거나 Cook 지점이면 행을 만들지 않는다.
TEST(WorldExpandedReference_SaveCheckBuildsRows) {
    ReferenceWorld env(WorldKind::Editor);
    REQUIRE(env.Ready());
    World& world = *env.world;
    const ObjectHandle level = world.PersistentLevel();
    const ObjectHandle probe = env.SpawnProbe(level);
    REQUIRE(!probe.IsNull());
    const ObjectHandle expanded = env.Expand(ExpandedEntity);
    REQUIRE(!expanded.IsNull());
    const ObjectHandle part = env.PartOf(expanded);
    REQUIRE(!part.IsNull());
    auto marker = world.AddComponent<EditorMarkerComponent>(expanded);
    REQUIRE(marker);
    const auto refer = [&](ExpandedReferenceProbe& value) noexcept {
        value.single = WeakObjectRef<Object>(expanded);
        value.locked = WeakObjectRef<Object>(part);
        REQUIRE(value.list.TryPushBack(WeakObjectRef<Object>()));
        REQUIRE(value.list.TryPushBack(WeakObjectRef<Object>(part)));
        value.link.target = WeakObjectRef<Object>(expanded);
#if ROCKS_WITH_EDITOR_DATA
        value.editorWeak = WeakObjectRef<Object>(part);
#endif
    };
    REQUIRE(world.With<ExpandedReferenceProbe>(probe, refer));

    Array<LevelDiagnostic> found(env.allocator);
    Array<LevelExpandedReference> rows(env.allocator);
    REQUIRE(ValidateLevelForSave(world.Objects(), world.Objects().Types(), world.Access(), level,
                                 LevelCheckPoint::EditorSave, found, &rows));
    CHECK(found.IsEmpty());
#if ROCKS_WITH_EDITOR_DATA
    constexpr usize ExpectedRows = 5;
#else
    constexpr usize ExpectedRows = 4;
#endif
    REQUIRE(rows.Size() == ExpectedRows);
    // 행마다 경로가 대상을 다시 읽고 대상 값이 같은 대상으로 풀린다. 자리별 표지를 센다(순서는
    // 인코더 훑기 순 — 아래에서 같은 상태의 같은 행을 따로 본다).
    usize toActor = 0;
    usize toPart = 0;
    usize indexed = 0;
    usize members = 0;
    usize editorOnlyRows = 0;
    for (const LevelExpandedReference& row : rows) {
        CHECK(row.referrer.Handle() == probe);
        CHECK(row.target.entity == ExpandedEntity);
        const ObjectHandle read = env.ReadRow(row);
        auto ref = row.target.ToRef(env.allocator);
        REQUIRE(ref);
        CHECK(world.Resolve(ref.Value(), level) == read);
        if (read == expanded) {
            ++toActor;
            CHECK(row.target.subPath.IsEmpty());
        } else {
            CHECK(read == part);
            ++toPart;
            CHECK(SameText(row.target.subPath, StringView("part")));
        }

        indexed += row.path[0].indexed && row.path[0].index == 1 ? 1 : 0;
        members += row.path.Size() == 2 ? 1 : 0;
        editorOnlyRows += row.editorOnly ? 1 : 0;
    }

    CHECK(toActor == 2);
    CHECK(toPart == ExpectedRows - 2);
    CHECK(indexed == 1);
    CHECK(members == 1);
    CHECK(editorOnlyRows == ExpectedRows - 4);

    // 같은 상태면 같은 행이다.
    Array<LevelExpandedReference> again(env.allocator);
    REQUIRE(ValidateLevelForSave(world.Objects(), world.Objects().Types(), world.Access(), level,
                                 LevelCheckPoint::EditorSave, found, &again));
    REQUIRE(again.Size() == rows.Size());
    for (usize index = 0; index < rows.Size(); ++index) {
        CHECK(again[index].path.Size() == rows[index].path.Size());
        CHECK(again[index].path[0].field == rows[index].path[0].field);
        CHECK(SameText(again[index].target.subPath, rows[index].target.subPath.View()));
    }

    // EditorOnly 클래스 대상(펼친 Actor의 EditorOnly Component)은 editorOnly 행이다.
    REQUIRE(world.With<ExpandedReferenceProbe>(probe, [&](ExpandedReferenceProbe& value) noexcept {
        value.single = WeakObjectRef<Object>(marker.Value());
    }));
    REQUIRE(ValidateLevelForSave(world.Objects(), world.Objects().Types(), world.Access(), level,
                                 LevelCheckPoint::EditorSave, found, &rows));
    REQUIRE(rows.Size() == ExpectedRows);
    usize markerRows = 0;
    for (const LevelExpandedReference& row : rows) {
        if (env.ReadRow(row) == marker.Value()) {
            ++markerRows;
            CHECK(row.editorOnly);
            CHECK(!row.target.subPath.IsEmpty());
        }
    }

    CHECK(markerRows == 1);

    // 행 인자가 없어도 위반이 아니고, Cook 지점은 행을 건드리지 않는다.
    REQUIRE(ValidateLevelForSave(world.Objects(), world.Objects().Types(), world.Access(), level,
                                 LevelCheckPoint::EditorSave, found));
    REQUIRE(ValidateLevelForSave(world.Objects(), world.Objects().Types(), world.Access(), level,
                                 LevelCheckPoint::Cook, found, &rows));
    CHECK(rows.Size() == ExpectedRows);

    // Map 값 자리는 경로로 다시 가리킬 수 없어 행이 아니라 위반이다.
    REQUIRE(world.With<ExpandedReferenceProbe>(probe, [&](ExpandedReferenceProbe& value) noexcept {
        REQUIRE(value.keyed.Insert(7, WeakObjectRef<Object>(expanded)));
    }));
    auto rejected = ValidateLevelForSave(world.Objects(), world.Objects().Types(), world.Access(),
                                         level, LevelCheckPoint::EditorSave, found, &rows);
    REQUIRE(!rejected);
    CHECK(rejected.Error() == ErrorCode::InvalidArgument);
    REQUIRE(found.Size() == 1);
    CHECK(found[0].code == LevelDiagnosticCode::ExpandedPrefabReference);
    CHECK(found[0].object == probe);
    CHECK(found[0].target == expanded);
    CHECK(SameText(found[0].fieldPath, StringView("keyed[...]")));
    REQUIRE(world.Shutdown());
}

// 되살리기: Actor 대상·subPath 대상은 ReadOnly 자리에도 쓰고, 없는 대상(subPath·entity)은 null로 둔
// 고아, referrer null·잘못된 경로도 고아다(오류 아님). 끝나면 행이 비고, 이 World의 Level이 아니면
// StaleHandle이다.
TEST(WorldExpandedReference_ApplyRestoresAndCountsOrphans) {
    ReferenceWorld env(WorldKind::Game);
    REQUIRE(env.Ready());
    World& world = *env.world;
    const ObjectHandle level = world.PersistentLevel();
    const ObjectHandle probe = env.SpawnProbe(level);
    REQUIRE(!probe.IsNull());
    const ObjectHandle expanded = env.Expand(ExpandedEntity);
    REQUIRE(!expanded.IsNull());
    const ObjectHandle part = env.PartOf(expanded);
    REQUIRE(world.With<ExpandedReferenceProbe>(probe, [&](ExpandedReferenceProbe& value) noexcept {
        REQUIRE(value.list.TryPushBack(WeakObjectRef<Object>()));
    }));

    Array<LevelExpandedReference> rows(env.allocator);
    REQUIRE(rows.TryPushBack(env.Row(probe, "single", ExpandedEntity, "")));
    REQUIRE(rows.TryPushBack(env.Row(probe, "locked", ExpandedEntity, "part")));
    REQUIRE(rows.TryPushBack(env.Row(probe, "list[0]", ExpandedEntity, "missing")));
    REQUIRE(rows.TryPushBack(env.Row(probe, "link.target", MissingEntity, "")));
    REQUIRE(rows.TryPushBack(env.Row(ObjectHandle{}, "single", ExpandedEntity, "")));
    LevelExpandedReference bad = env.Row(probe, "single", ExpandedEntity, "");
    bad.path[0].field = UnknownField;
    REQUIRE(rows.TryPushBack(Move(bad)));
    REQUIRE(detail::LevelGraphTestAccess::SetExpandedReferences(world, level, Move(rows)));
    CHECK(env.RowCount(level) == 6);

    auto applied = world.ApplyLevelExpandedReferences(level, false);
    REQUIRE(applied);
    CHECK(applied.Value().applied == 2);
    CHECK(applied.Value().orphaned == 4);
    CHECK(env.ReadWeak(probe, "single") == expanded);
    CHECK(env.ReadWeak(probe, "locked") == part);
    CHECK(env.ReadWeak(probe, "list[0]") == ObjectHandle{});
    CHECK(env.ReadWeak(probe, "link.target") == ObjectHandle{});
    CHECK(env.RowCount(level) == 0);

    // 행이 없으면 아무것도 하지 않는다. Level이 아닌 handle은 StaleHandle이다.
    auto empty = world.ApplyLevelExpandedReferences(level, true);
    REQUIRE(empty);
    CHECK(empty.Value().applied == 0 && empty.Value().orphaned == 0);
    auto stale = world.ApplyLevelExpandedReferences(probe, false);
    CHECK(!stale && stale.Error() == ErrorCode::StaleHandle);
    REQUIRE(world.Shutdown());
}

// 레벨 인스턴스로 편입한 Level의 행은 그 인스턴스 안 지역 값으로 풀린다(원본 Level의 같은 Actor가
// 아니라 인스턴스의 Actor). 인스턴스에 없는 entity는 다른 Level의 Actor로 풀리지 않고 고아다.
TEST(WorldExpandedReference_ApplyResolvesInsideLevelInstance) {
    ReferenceWorld env(WorldKind::Game);
    REQUIRE(env.Ready());
    World& world = *env.world;
    auto source = world.CreateLevel("Source");
    REQUIRE(source);
    const ObjectHandle sourceProbe = env.SpawnProbe(source.Value());
    REQUIRE(!sourceProbe.IsNull());
    SpawnParams params;
    params.level = source.Value();
    auto target = world.SpawnActor<Actor>(params);
    REQUIRE(target);
    auto stored = world.With<Actor>(target.Value(),
                                    [](Actor& value) noexcept { return value.GetEntityGuid(); });
    REQUIRE(stored);

    auto reloaded = env.SaveAndReload(source.Value());
    REQUIRE(reloaded);
    const ObjectHandle loadedLevel = reloaded.Value().Handle();
    ObjectHandle loadedProbe;
    REQUIRE(world.With<Level>(loadedLevel, [&](Level& value) noexcept {
        const ObjectHandle holder = value.Actors()[0];
        REQUIRE(world.With<Actor>(
            holder, [&](Actor& actor) noexcept { loadedProbe = actor.Components()[0]; }));
    }));
    LevelAdoptOptions options;
    options.levelInstanceGuid = LevelInstance;
    auto adopted = world.AdoptLevel(Move(reloaded.Value()), Move(options));
    REQUIRE(adopted);

    Array<LevelExpandedReference> rows(env.allocator);
    REQUIRE(rows.TryPushBack(env.Row(loadedProbe, "single", stored.Value(), "")));
    REQUIRE(detail::LevelGraphTestAccess::SetExpandedReferences(world, adopted.Value().level,
                                                                Move(rows)));
    auto applied = world.ApplyLevelExpandedReferences(adopted.Value().level, true);
    REQUIRE(applied);
    CHECK(applied.Value().applied == 1 && applied.Value().orphaned == 0);
    const ObjectHandle instanced = world.FindActorByEntityId(
        DeriveGuid(World::LevelInstanceEntityDomain, LevelInstance, stored.Value()));
    REQUIRE(!instanced.IsNull());
    CHECK(instanced != target.Value());
    CHECK(env.ReadWeak(loadedProbe, "single") == instanced);

    // 인스턴스에 없는 entity는 그 값을 World 안 ID로 가진 다른 Level의 Actor에 묶이지 않고 고아다
    // (행은 정의상 같은 Level — World::Resolve의 World 색인 갈래를 쓰지 않는다).
    auto outside = world.SpawnActor<Actor>(params);
    REQUIRE(outside);
    auto outsideEntity = world.With<Actor>(
        outside.Value(), [](Actor& value) noexcept { return value.GetEntityGuid(); });
    REQUIRE(outsideEntity);
    CHECK(world.FindActorByEntityId(outsideEntity.Value()) == outside.Value());
    Array<LevelExpandedReference> stray(env.allocator);
    REQUIRE(stray.TryPushBack(env.Row(loadedProbe, "locked", outsideEntity.Value(), "")));
    REQUIRE(detail::LevelGraphTestAccess::SetExpandedReferences(world, adopted.Value().level,
                                                                Move(stray)));
    auto strayApplied = world.ApplyLevelExpandedReferences(adopted.Value().level, false);
    REQUIRE(strayApplied);
    CHECK(strayApplied.Value().applied == 0 && strayApplied.Value().orphaned == 1);
    CHECK(env.ReadWeak(loadedProbe, "locked") == ObjectHandle{});
    REQUIRE(world.Shutdown());
}

// 편집 World는 대상을 찾지 못한 행을 보관해 저장 검증이 만든 행 사이의 제자리에 다시 끼운다. 자리에
// 값을 넣었거나 배열의 원소 수를 바꾸면 버리고, referrer를 지웠으면 끼우지 않는다. 대상이 생기면
// 잇는다. 끼우다 할당이 실패하면 아무것도 바뀌지 않는다.
TEST(WorldExpandedReference_KeepsOrphansForSave) {
    ReferenceWorld env(WorldKind::Editor);
    REQUIRE(env.Ready());
    World& world = *env.world;
    const ObjectHandle level = world.PersistentLevel();
    const ObjectHandle probe = env.SpawnProbe(level);
    const ObjectHandle other = env.SpawnProbe(level);
    const ObjectHandle expanded = env.Expand(ExpandedEntity);
    REQUIRE(!probe.IsNull() && !other.IsNull() && !expanded.IsNull());
    const auto refer = [&](ExpandedReferenceProbe& value) noexcept {
        value.single = WeakObjectRef<Object>(expanded);
        value.locked = WeakObjectRef<Object>(expanded);
        value.link.target = WeakObjectRef<Object>(expanded);
        for (usize index = 0; index < 3; ++index) {
            REQUIRE(value.list.TryPushBack(WeakObjectRef<Object>(expanded)));
        }
    };
    REQUIRE(world.With<ExpandedReferenceProbe>(probe, refer));
    REQUIRE(world.With<ExpandedReferenceProbe>(other, refer));
    const auto collect = [&](Array<LevelExpandedReference>& rows) noexcept {
        Array<LevelDiagnostic> found(env.allocator);
        return ValidateLevelForSave(world.Objects(), world.Objects().Types(), world.Access(), level,
                                    LevelCheckPoint::EditorSave, found, &rows)
            .IsOk();
    };
    const auto same = [](const Array<LevelExpandedReference>& left,
                         const Array<LevelExpandedReference>& right) noexcept {
        bool equal = left.Size() == right.Size();
        for (usize index = 0; equal && index < left.Size(); ++index) {
            const LevelExpandedReference& a = left[index];
            const LevelExpandedReference& b = right[index];
            equal = a.referrer.Handle() == b.referrer.Handle() && a.editorOnly == b.editorOnly &&
                    a.target.entity == b.target.entity &&
                    SameText(a.target.subPath, b.target.subPath.View()) &&
                    a.path.Size() == b.path.Size();
            for (usize step = 0; equal && step < a.path.Size(); ++step) {
                equal = a.path[step].field == b.path[step].field &&
                        a.path[step].indexed == b.path[step].indexed &&
                        a.path[step].index == b.path[step].index;
            }
        }

        return equal;
    };

    // 저장한 행이다. 객체마다 여섯이고 그 가운데 하나 걸러 하나의 대상이 없어졌다.
    Array<LevelExpandedReference> stored(env.allocator);
    REQUIRE(collect(stored));
    REQUIRE(stored.Size() == 12);
    for (usize index = 0; index < stored.Size(); index += 2) {
        stored[index].target.entity = MissingEntity;
    }

    const auto clear = [](ExpandedReferenceProbe& value) noexcept {
        value.single = WeakObjectRef<Object>();
        value.locked = WeakObjectRef<Object>();
        value.link.target = WeakObjectRef<Object>();
        for (WeakObjectRef<Object>& item : value.list) {
            item = WeakObjectRef<Object>();
        }
    };
    const auto load = [&]() noexcept {
        REQUIRE(world.With<ExpandedReferenceProbe>(probe, clear));
        REQUIRE(world.With<ExpandedReferenceProbe>(other, clear));
        Array<LevelExpandedReference> rows(env.allocator);
        for (const LevelExpandedReference& row : stored) {
            LevelExpandedReference copy(env.allocator);
            copy.referrer = row.referrer;
            copy.target.entity = row.target.entity;
            REQUIRE(copy.target.subPath.TryAssign(row.target.subPath.View()));
            REQUIRE(copy.path.TryAppend(row.path.View()));
            copy.editorOnly = row.editorOnly;
            REQUIRE(rows.TryPushBack(Move(copy)));
        }

        REQUIRE(detail::LevelGraphTestAccess::SetExpandedReferences(world, level, Move(rows)));
        auto applied = world.ApplyLevelExpandedReferences(level, false);
        REQUIRE(applied);
        CHECK(applied.Value().applied == 6 && applied.Value().orphaned == 6);
        CHECK(applied.Value().kept == 6);
    };
    const auto keptCount = [&]() noexcept {
        auto count = world.GetKeptReferenceCount(level);
        return count ? count.Value() : ~uint32{0};
    };

    load();
    CHECK(env.RowCount(level) == 0 && keptCount() == 6);
    // 고치지 않았으면 저장할 행이 읽은 행과 같다. 두 번 저장해도 같다.
    for (int32 pass = 0; pass < 2; ++pass) {
        Array<LevelExpandedReference> rows(env.allocator);
        REQUIRE(collect(rows));
        CHECK(rows.Size() == 6);
        auto merged = world.MergeKeptReferences(level, rows);
        REQUIRE(merged);
        CHECK(merged.Value() == 6);
        CHECK(same(rows, stored));
        world.DropReplacedReferences(level);
        CHECK(keptCount() == 6);
    }

    // 끼우는 동안의 할당 실패는 행과 보관을 바꾸지 않는다.
    {
        NFailAllocator failing(env.allocator);
        Array<LevelExpandedReference> rows(failing);
        REQUIRE(collect(rows));
        Array<LevelExpandedReference> before(env.allocator);
        REQUIRE(collect(before));
        bool merged = false;
        for (uint64 attempt = 1; attempt < 200 && !merged; ++attempt) {
            failing.FailOnAttempt(attempt);
            auto done = world.MergeKeptReferences(level, rows);
            merged = done.IsOk();
            if (!merged) {
                CHECK(done.Error() == ErrorCode::OutOfMemory);
                CHECK(same(rows, before) && keptCount() == 6);
            }
        }

        failing.DisableFailure();
        CHECK(merged && same(rows, stored));
    }

    // probe의 배열을 늘리면 그 배열의 행만 내지 않는다. 버리기 전에 되돌리면 다시 낸다.
    usize listRows = 0;
    usize probeRows = 0;
    for (usize index = 0; index < stored.Size(); index += 2) {
        if (stored[index].referrer.Handle() == probe) {
            ++probeRows;
            listRows += stored[index].path[0].indexed ? 1 : 0;
        }
    }

    REQUIRE(probeRows == 3 && listRows != 0);
    REQUIRE(world.With<ExpandedReferenceProbe>(probe, [](ExpandedReferenceProbe& value) noexcept {
        REQUIRE(value.list.TryPushBack(WeakObjectRef<Object>()));
    }));
    {
        Array<LevelExpandedReference> rows(env.allocator);
        REQUIRE(collect(rows));
        REQUIRE(world.MergeKeptReferences(level, rows));
        CHECK(rows.Size() == 12 - listRows);
        CHECK(keptCount() == 6);
    }

    REQUIRE(world.With<ExpandedReferenceProbe>(probe, [](ExpandedReferenceProbe& value) noexcept {
        REQUIRE(value.list.TryRemoveAt(value.list.Size() - 1));
    }));
    {
        Array<LevelExpandedReference> rows(env.allocator);
        REQUIRE(collect(rows));
        REQUIRE(world.MergeKeptReferences(level, rows));
        CHECK(same(rows, stored));
    }

    REQUIRE(world.With<ExpandedReferenceProbe>(probe, [](ExpandedReferenceProbe& value) noexcept {
        REQUIRE(value.list.TryPushBack(WeakObjectRef<Object>()));
    }));
    world.DropReplacedReferences(level);
    CHECK(keptCount() == 6 - listRows);

    // 다른 자리에는 값을 넣는다.
    REQUIRE(world.With<ExpandedReferenceProbe>(probe, refer));
    {
        Array<LevelExpandedReference> rows(env.allocator);
        REQUIRE(collect(rows));
        const usize fresh = rows.Size();
        REQUIRE(world.MergeKeptReferences(level, rows));
        CHECK(rows.Size() == fresh + 3);
        world.DropReplacedReferences(level);
        CHECK(keptCount() == 3);
    }

    // 지운 객체의 행은 끼우지 않는다.
    REQUIRE(world.DestroyComponent(other));
    REQUIRE(world.Settle());
    {
        Array<LevelExpandedReference> rows(env.allocator);
        REQUIRE(collect(rows));
        const usize fresh = rows.Size();
        REQUIRE(world.MergeKeptReferences(level, rows));
        CHECK(rows.Size() == fresh);
        // 지우기를 되돌릴 수 있으므로 보관은 남는다.
        world.DropReplacedReferences(level);
        CHECK(keptCount() == 3);
    }

    world.DropReplacedReferences(probe);
    CHECK(world.GetKeptReferenceCount(probe).Error() == ErrorCode::StaleHandle);
    REQUIRE(world.Shutdown());
}

// 보관한 행의 대상이 생기면 빈 자리를 채운다. 쿠킹 길과 게임 World는 보관하지 않는다.
TEST(WorldExpandedReference_RestoresKeptOrphans) {
    for (const WorldKind kind : {WorldKind::Editor, WorldKind::Game}) {
        ReferenceWorld env(kind);
        REQUIRE(env.Ready());
        World& world = *env.world;
        const ObjectHandle level = world.PersistentLevel();
        const ObjectHandle probe = env.SpawnProbe(level);
        REQUIRE(!probe.IsNull());
        for (const bool cooked : {true, false}) {
            Array<LevelExpandedReference> rows(env.allocator);
            REQUIRE(rows.TryPushBack(env.Row(probe, "single", ExpandedEntity, "")));
            REQUIRE(rows.TryPushBack(env.Row(probe, "locked", ExpandedEntity, "part")));
            REQUIRE(rows.TryPushBack(env.Row(probe, "link.target", MissingEntity, "")));
            REQUIRE(detail::LevelGraphTestAccess::SetExpandedReferences(world, level, Move(rows)));
            auto applied = world.ApplyLevelExpandedReferences(level, cooked);
            REQUIRE(applied);
            CHECK(applied.Value().orphaned == 3);
            CHECK(applied.Value().kept == (kind == WorldKind::Editor && !cooked ? 3u : 0u));
        }

        const ObjectHandle expanded = env.Expand(ExpandedEntity);
        REQUIRE(!expanded.IsNull());
        auto remaining = world.RestoreKeptReferences(level);
        REQUIRE(remaining);
        const bool editor = kind == WorldKind::Editor;
        CHECK(remaining.Value() == (editor ? 1u : 0u));
        CHECK(env.ReadWeak(probe, "single") == (editor ? expanded : ObjectHandle{}));
        CHECK(env.ReadWeak(probe, "locked") == (editor ? env.PartOf(expanded) : ObjectHandle{}));
        CHECK(env.ReadWeak(probe, "link.target") == ObjectHandle{});
        REQUIRE(world.Shutdown());
    }
}

// 쿠킹 Strip은 editorOnly 행, referrer가 null인 행, 뺀 EditorOnly Actor 아래 referrer의 행을 순서를
// 지키며 빼고 나머지를 남긴다.
TEST(WorldExpandedReference_StripPrunesRows) {
    ReferenceWorld env(WorldKind::Editor);
    REQUIRE(env.Ready());
    World& world = *env.world;
    auto source = world.CreateLevel("Strip");
    REQUIRE(source);
    REQUIRE(!env.SpawnProbe(source.Value()).IsNull());
    SpawnParams params;
    params.level = source.Value();
    auto marker = world.SpawnActor<EditorMarkerActor>(params);
    REQUIRE(marker);
    REQUIRE(world.AddComponent<ExpandedReferenceProbe>(marker.Value()));

    auto reloaded = env.SaveAndReload(source.Value());
    REQUIRE(reloaded);
    const ObjectHandle loadedLevel = reloaded.Value().Handle();
    ObjectHandle keptProbe;
    ObjectHandle droppedProbe;
    REQUIRE(world.With<Level>(loadedLevel, [&](Level& value) noexcept {
        // 0번은 편집 World Level의 WorldSettings다.
        REQUIRE(value.Actors().Size() == 3);
        REQUIRE(world.With<Actor>(
            value.Actors()[1], [&](Actor& actor) noexcept { keptProbe = actor.Components()[0]; }));
        REQUIRE(world.With<Actor>(value.Actors()[2], [&](Actor& actor) noexcept {
            droppedProbe = actor.Components()[0];
        }));
    }));

    Array<LevelExpandedReference> rows(env.allocator);
    REQUIRE(rows.TryPushBack(env.Row(keptProbe, "single", ExpandedEntity, "")));
    LevelExpandedReference editorRow = env.Row(keptProbe, "locked", ExpandedEntity, "part");
    editorRow.editorOnly = true;
    REQUIRE(rows.TryPushBack(Move(editorRow)));
    REQUIRE(rows.TryPushBack(env.Row(droppedProbe, "single", ExpandedEntity, "")));
    REQUIRE(rows.TryPushBack(env.Row(ObjectHandle{}, "single", ExpandedEntity, "")));
    REQUIRE(rows.TryPushBack(env.Row(keptProbe, "list[0]", ExpandedEntity, "part")));
    REQUIRE(detail::LevelGraphTestAccess::SetExpandedReferences(world, loadedLevel, Move(rows)));

    Array<LevelDiagnostic> found(env.allocator);
    auto stripped =
        StripEditorOnlyLevelObjects(world.Objects(), world.Access(), loadedLevel, found);
    REQUIRE(stripped);
    CHECK(stripped.Value().removedActors == 1);
    CHECK(stripped.Value().removedReferences == 3);
    REQUIRE(world.With<Level>(loadedLevel, [&](Level& value) noexcept {
        const Span<const LevelExpandedReference> kept = value.ExpandedReferences();
        REQUIRE(kept.Size() == 2);
        CHECK(kept[0].referrer.Handle() == keptProbe && kept[0].target.subPath.IsEmpty());
        CHECK(kept[1].referrer.Handle() == keptProbe && kept[1].path[0].indexed);
    }));
    reloaded.Value().Reset();
    REQUIRE(world.Shutdown());
}

} // namespace world_expanded_reference_tests_file
