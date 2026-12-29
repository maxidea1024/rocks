#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/RegistryEditing.h>
#include <EditorBackend/Transactions/ObjectReplaceScope.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorBackend/WorldEditing/StructuralEdits.h>
#include <Object/EditObjects.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/World.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.h>

// 지운 동안 클래스가 새 revision이 된 객체의 값 기록 시험이다(Docs/Design/RocksStrata/
// 15-Transactions.ko.md 15.13절 3): 편집 → 삭제 → Sparks reload → 삭제 undo → 편집 undo·redo가
// 되살린 객체의 지금 형에 쓰이고, 지금 형에 맞지 않는 필드 기록만 버린다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace revived_rebind_tests_file {

using editor::DestroyActorsRecorded;
using editor::ObjectRemapInput;
using editor::ObjectReplaceScope;
using editor::RegistryEditing;
using editor::TransactionHistory;
using editor::TransactionScope;
using world_fixture::SaveActor;

namespace {

constexpr double RevivedFrameSeconds = 1.0 / 60.0;

// SaveActor를 token으로 따로 등록한 편집 World다(소멸: 편집 기반 → World → 등록).
struct Fixture {
    Fixture() noexcept : revisedFields(allocator), types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk();
        auto token = GeneratedType<SaveActor>::Register(types);
        registered = registered && token.IsOk();
        if (token) {
            actorToken = token.Value();
            hasToken = true;
        }

        WorldDesc desc;
        desc.name = "RevivedRebind";
        desc.context = {0x52455649ull, 1u};
        desc.timeStep = {RevivedFrameSeconds, 0.25, 8};
        desc.kind = WorldKind::Editor;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return;
        }

        world = Move(created.Value());
        auto made = UniquePtr<RegistryEditing>::TryMake(allocator, allocator, world->Objects(),
                                                        world->Access());
        if (made) {
            editing = Move(made.Value());
        }
    }

    ~Fixture() {
        editing.Reset();
        world.Reset();
        if (hasToken) {
            CHECK(types.Unregister(actorToken).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    bool Start() noexcept {
        return registered && world && editing && world->Initialize().IsOk() &&
               editing->Start().IsOk();
    }

    TransactionHistory& History() noexcept {
        return editing->History();
    }

    ObjectHandle Spawn() noexcept {
        auto spawned = world->SpawnActor<SaveActor>();
        return spawned ? spawned.Value() : ObjectHandle{};
    }

    // actor의 최상위 필드 name에 value를 기록되는 편집으로 쓴다(열린 Transaction 안).
    bool Edit(ObjectHandle actor, StringView name, const FieldValue& value) noexcept {
        auto lease = types.Acquire(TypeIdOf<SaveActor>());
        PropertyPathBuffer path;
        if (!lease || !ParsePropertyPath(lease.Value(), name, path)) {
            return false;
        }

        const ObjectHandle objects[] = {actor};
        auto edited = EditField(world->Objects(), world->Access(), objects, path.View(), value,
                                EditChangeKind::Committed, EditOrigin::User);
        return edited && edited.Value().written == 1;
    }

    bool EditScore(ObjectHandle actor, int32 score) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::Int32;
        value.signedInteger = score;
        return Edit(actor, StringView("score"), value);
    }

    bool EditAsset(ObjectHandle actor, Guid asset) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::SoftObjectReference;
        value.guid = asset;
        return Edit(actor, StringView("asset"), value);
    }

    int32 ScoreOf(ObjectHandle actor) noexcept {
        auto score =
            world->With<SaveActor>(actor, [](SaveActor& value) noexcept { return value.score; });
        return score ? score.Value() : -1;
    }

    bool IsAlive(ObjectHandle handle) noexcept {
        auto state = world->Objects().InspectLifecycle(world->Access(), handle);
        return state && state.Value() == ObjectLifecycle::Alive;
    }

    bool Destroy(ObjectHandle actor) noexcept {
        TransactionScope scope(History(), "Delete Actor");
        const ObjectHandle actors[] = {actor};
        return DestroyActorsRecorded(History(), *world, actors).IsOk();
    }

    // SaveActor의 새 revision을 등록하고 기록부에 알린다(살아 있는 SaveActor가 없는 reload).
    // retypeAsset이면 asset의 기대 타입이 바뀐다.
    bool Reload(bool retypeAsset) noexcept {
        TypeSchema schema = GeneratedType<SaveActor>::Schema();
        revisedFields.Clear();
        if (!revisedFields.TryAppend(schema.fields)) {
            return false;
        }

        for (FieldSchema& field : revisedFields) {
            if (retypeAsset &&
                StringView(field.name.Data(), field.name.Size()) == StringView("asset")) {
                field.value.type = TypeIdOf<SaveActor>();
            }
        }

        schema.fields = revisedFields.View();
        auto next = types.RegisterRevision(actorToken, schema, GeneratedType<SaveActor>::Ops());
        if (!next) {
            return false;
        }

        actorToken = next.Value();
        ObjectReplaceScope scope(History());
        if (!scope.IsOpen()) {
            return false;
        }

        const TypeId revised[] = {TypeIdOf<SaveActor>()};
        auto remapped = History().RemapObjects(ObjectRemapInput{{}, {}, revised});
        return remapped && !remapped.Value().reset && remapped.Value().droppedFields == 0;
    }

    SystemAllocator allocator;
    // revision 스키마의 필드다(등록부보다 오래 산다 — 먼저 선언).
    Array<FieldSchema> revisedFields;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken actorToken;
    bool hasToken = false;
    bool registered = false;
    UniquePtr<World> world;
    UniquePtr<RegistryEditing> editing;
};

} // namespace

// 배치가 같은 새 revision: 지운 동안 묶지 못한 값 기록이 되살린 객체의 지금 형에 묶여 undo·redo가
// 모두 쓰인다.
TEST(RevivedRebind_ValueRecordFollowsNewRevision) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    const ObjectHandle actor = fixture.Spawn();
    REQUIRE(!actor.IsNull());
    {
        TransactionScope scope(history, "Set Score");
        REQUIRE(fixture.EditScore(actor, 7));
    }

    REQUIRE(fixture.Destroy(actor));
    REQUIRE(!fixture.IsAlive(actor));
    REQUIRE(fixture.Reload(false));
    REQUIRE(history.UndoCount() == 2);

    REQUIRE(history.Undo());
    REQUIRE(fixture.IsAlive(actor));
    CHECK(fixture.ScoreOf(actor) == 7);
    auto undone = history.Undo();
    REQUIRE(undone);
    CHECK(undone.Value().objects.written == 1);
    CHECK(undone.Value().objects.failed == 0);
    CHECK(undone.Value().droppedFields == 0);
    CHECK(fixture.ScoreOf(actor) == 0);

    auto redone = history.Redo();
    REQUIRE(redone);
    CHECK(redone.Value().objects.written == 1);
    CHECK(fixture.ScoreOf(actor) == 7);
    REQUIRE(history.Redo());
    CHECK(!fixture.IsAlive(actor));
}

// 삭제와 편집이 한 Transaction이다: undo가 구조 단계로 되살린 바로 뒤에 앞 값 단계를 지금 형에 묶어
// 쓴다.
TEST(RevivedRebind_SameTransactionReviveAndValue) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    const ObjectHandle actor = fixture.Spawn();
    REQUIRE(!actor.IsNull());
    {
        TransactionScope scope(history, "Edit And Delete");
        REQUIRE(fixture.EditScore(actor, 7));
        const ObjectHandle actors[] = {actor};
        REQUIRE(DestroyActorsRecorded(history, *fixture.world, actors));
    }

    REQUIRE(!fixture.IsAlive(actor));
    REQUIRE(fixture.Reload(false));
    REQUIRE(history.UndoCount() == 1);
    auto undone = history.Undo();
    REQUIRE(undone);
    CHECK(undone.Value().structuralApplied == 1);
    CHECK(undone.Value().objects.written == 1);
    CHECK(undone.Value().objects.failed == 0);
    REQUIRE(fixture.IsAlive(actor));
    CHECK(fixture.ScoreOf(actor) == 0);
}

// 지금 형에 맞지 않는 필드 기록만 버리고 나머지 필드는 쓴다. 남은 필드가 없는 대상은 실패가 아니라
// 빈 단계다.
TEST(RevivedRebind_UnfitFieldIsDropped) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    const ObjectHandle actor = fixture.Spawn();
    REQUIRE(!actor.IsNull());
    {
        TransactionScope scope(history, "Set Asset");
        REQUIRE(fixture.EditAsset(actor, Guid{0x51, 1}));
    }

    {
        TransactionScope scope(history, "Set Both");
        REQUIRE(fixture.EditAsset(actor, Guid{0x51, 2}));
        REQUIRE(fixture.EditScore(actor, 7));
    }

    REQUIRE(fixture.Destroy(actor));
    REQUIRE(fixture.Reload(true));
    REQUIRE(history.UndoCount() == 3);

    REQUIRE(history.Undo());
    REQUIRE(fixture.IsAlive(actor));
    auto both = history.Undo();
    REQUIRE(both);
    CHECK(both.Value().droppedFields == 1);
    CHECK(both.Value().objects.written == 1);
    CHECK(both.Value().objects.failed == 0);
    CHECK(fixture.ScoreOf(actor) == 0);

    auto only = history.Undo();
    REQUIRE(only);
    CHECK(only.Value().droppedFields == 1);
    CHECK(only.Value().objects.written == 0);
    CHECK(only.Value().objects.failed == 0);

    // 버린 기록은 다시 세지 않는다.
    auto redone = history.Redo();
    REQUIRE(redone);
    CHECK(redone.Value().droppedFields == 0);
    auto score = history.Redo();
    REQUIRE(score);
    CHECK(score.Value().objects.written == 1);
    CHECK(fixture.ScoreOf(actor) == 7);
}

} // namespace revived_rebind_tests_file

#endif
