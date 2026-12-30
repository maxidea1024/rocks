#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/EntityReferenceRead.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/EntityReferenceFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 엔티티 참조 명령과 읽기 시험이다(Docs/Design/RocksStrata/18-SelectionAndCommands/ 18.6절 명령 표
// SetEntityReference, 29장 ST6d16): Actor와 Component, 여러 대상, 배열 원소, 다른 Level의 대상,
// setter가 있는 필드의 한 번 쓰기, 비우기, 바뀜 없음은 기록 없음, undo·redo, 거부, 풀리지 않는 값.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace entity_reference_command_tests_file {

using editor::AnyRevision;
using editor::CommandHeader;
using editor::CommandIssue;
using editor::CommandResult;
using editor::CommandStatus;
using editor::EditCommands;
using editor::EditDocuments;
using editor::EntityReferenceValue;
using editor::TransactionHistory;
using editor::WorldDocument;
using world_fixture::EntityReferenceProbeComponent;

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;

class ReferenceActor final : public Actor {
    ROCKS_NATIVE_TYPE(ReferenceActor, Actor, 0x2f6b80d41c9e4a75ull, 0x8d13e5a7604cb29full)

public:
    explicit ReferenceActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

// 편집 World 하나와 그 문서·문서 테이블·명령이다(소멸: 등록 해제 → 문서 → World → 타입 등록).
struct Fixture {
    Fixture() noexcept
        : types(allocator), modules(types, allocator), names(allocator), documents(allocator),
          commands(allocator, documents) {
        registered = names.Initialize().IsOk() && RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        auto token = RegisterNativeClass<ReferenceActor>(types);
        registered = registered && token.IsOk();
        if (token) {
            actorToken = token.Value();
            hasToken = true;
        }

        WorldDesc desc;
        desc.name = "EntityReferenceCommands";
        desc.context = {0x45524546ull, 1};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.kind = WorldKind::Editor;
        desc.objects.names = &names;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return;
        }

        world = Move(created.Value());
        auto made = UniquePtr<WorldDocument>::TryMake(allocator, allocator, *world);
        if (made) {
            document = Move(made.Value());
        }
    }

    ~Fixture() {
        if (document && started) {
            documents.Unregister(*document);
        }

        document.Reset();
        world.Reset();
        if (hasToken) {
            CHECK(types.Unregister(actorToken).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
        CHECK(names.Shutdown().IsOk());
    }

    bool Start() noexcept {
        if (!registered || !world || !document || !world->Initialize().IsOk() ||
            !document->Start().IsOk()) {
            return false;
        }

        started = documents.Register(*document).IsOk();
        return started;
    }

    TransactionHistory& History() noexcept {
        return document->History();
    }

    CommandHeader Header(uint64 revision = AnyRevision) noexcept {
        CommandHeader header;
        header.requestId = ++requests;
        header.document = document->Id();
        header.expectedRevision = revision;
        return header;
    }

    // level(비면 기본 Level)에 Actor 하나와 그 probe를 만든다. Actor는 lastActor다.
    ObjectHandle MakeProbe(ObjectHandle level = {}) noexcept {
        SpawnParams params;
        params.level = level;
        auto actor = world->SpawnActor<ReferenceActor>(params);
        if (!actor) {
            return {};
        }

        lastActor = actor.Value();
        auto added = world->AddComponent<EntityReferenceProbeComponent>(actor.Value());
        return added ? added.Value() : ObjectHandle{};
    }

    // text 경로로 object를 쓴다.
    CommandResult Set(Span<const ObjectHandle> targets, StringView text, ObjectHandle object,
                      StringView title = {}, uint64 revision = AnyRevision) noexcept {
        PropertyPathBuffer path;
        CHECK(ParsePropertyPath(world->Objects(), world->Access(), targets[0], text, path).IsOk());
        return commands.SetEntityReference(Header(revision), targets, path.View(), object, title);
    }

    EntityReferenceValue Read(ObjectHandle target, StringView text) noexcept {
        PropertyPathBuffer path;
        CHECK(ParsePropertyPath(world->Objects(), world->Access(), target, text, path).IsOk());
        auto read = editor::ReadEntityReference(*world, target, path.View(), allocator);
        CHECK(read.IsOk());
        return read ? read.Value() : EntityReferenceValue{};
    }

    bool PointsAt(ObjectHandle target, StringView text, ObjectHandle object) noexcept {
        return Read(target, text) == EntityReferenceValue{.object = object};
    }

    uint32 AnchorAssigned(ObjectHandle target) noexcept {
        uint32 count = 0;
        (void)world->With<EntityReferenceProbeComponent>(
            target, [&count](EntityReferenceProbeComponent& value) noexcept {
                count = value.anchorAssigned;
                return Result<void>::Success();
            });
        return count;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    NamePool names;
    TypeRegistrationToken actorToken;
    bool hasToken = false;
    bool registered = false;
    bool started = false;
    UniquePtr<World> world;
    UniquePtr<WorldDocument> document;
    EditDocuments documents;
    EditCommands commands;
    ObjectHandle lastActor{};
    uint64 requests = 0;
};

bool RejectedWith(const CommandResult& result, CommandIssue issue, ErrorCode error,
                  uint32 target = NoTargetIndex) noexcept {
    return result.status == CommandStatus::Rejected && result.issue == issue &&
           result.error == error && result.targetIndex == target;
}

} // namespace

// Actor와 Component를 가리킨다. 여러 대상이 기록 하나고, 이미 그 값인 대상은 쓰지 않으며, 모두
// 그렇다면 기록이 없다. undo와 redo가 값 전체를 돌린다. null은 비운다.
TEST(EntityReference_CommandWritesAndUndoes) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.MakeProbe();
    const ObjectHandle second = fixture.MakeProbe();
    const ObjectHandle goal = fixture.MakeProbe();
    const ObjectHandle goalActor = fixture.lastActor;
    REQUIRE(!first.IsNull() && !second.IsNull() && !goal.IsNull());
    const ObjectHandle both[] = {first, second};
    const ObjectHandle one[] = {first};
    CHECK(fixture.PointsAt(first, "target", ObjectHandle{}));

    const uint64 revision = fixture.document->Revision();
    auto written = fixture.Set(one, "target", goalActor, {}, revision);
    CHECK(written.IsSuccess() && written.outcome.written == 1 && written.revision > revision);
    CHECK(fixture.History().NextUndoTitle() == StringView("Set Reference"));
    CHECK(fixture.PointsAt(first, "target", goalActor));

    // 첫 대상은 이미 그 값이다.
    written = fixture.Set(both, "target", goalActor, "Edit Target");
    CHECK(written.IsSuccess() && written.outcome.written == 1 && written.outcome.unchanged == 1);
    CHECK(fixture.History().NextUndoTitle() == StringView("Edit Target"));
    CHECK(fixture.PointsAt(second, "target", goalActor));
    const usize records = fixture.History().UndoCount();
    written = fixture.Set(both, "target", goalActor);
    CHECK(written.IsSuccess() && written.outcome.unchanged == 2);
    CHECK(fixture.History().UndoCount() == records);

    // Component는 subPath까지 바뀐다. undo 하나가 두 멤버를 함께 돌린다.
    written = fixture.Set(both, "target", goal);
    CHECK(written.IsSuccess() && written.outcome.written == 2);
    CHECK(fixture.PointsAt(first, "target", goal) && fixture.PointsAt(second, "target", goal));
    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(fixture.PointsAt(first, "target", goalActor) &&
          fixture.PointsAt(second, "target", goalActor));
    REQUIRE(fixture.commands.Redo(fixture.Header()).IsSuccess());
    CHECK(fixture.PointsAt(first, "target", goal) && fixture.PointsAt(second, "target", goal));

    written = fixture.Set(both, "target", ObjectHandle{});
    CHECK(written.IsSuccess() && written.outcome.written == 2);
    CHECK(fixture.PointsAt(first, "target", ObjectHandle{}));
    CHECK(fixture.PointsAt(second, "target", ObjectHandle{}));
}

// 배열 원소는 그 원소만 바뀐다. setter가 있는 필드는 쓰기·undo·redo마다 setter를 한 번 부른다.
TEST(EntityReference_CommandElementsAndSetters) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe();
    const ObjectHandle goal = fixture.MakeProbe();
    REQUIRE(!probe.IsNull() && !goal.IsNull());
    const ObjectHandle targets[] = {probe};
    auto grown = fixture.world->With<EntityReferenceProbeComponent>(
        probe, [](EntityReferenceProbeComponent& value) noexcept -> Result<void> {
            for (uint32 index = 0; index < 2; ++index) {
                if (auto added = value.others.TryEmplaceBack(value.others.GetAllocator()); !added) {
                    return Result<void>::Failure(added.Error());
                }
            }

            return Result<void>::Success();
        });
    REQUIRE(grown.IsOk());

    CHECK(fixture.Set(targets, "others[1]", goal).IsSuccess());
    CHECK(fixture.PointsAt(probe, "others[1]", goal));
    CHECK(fixture.PointsAt(probe, "others[0]", ObjectHandle{}));

    const uint32 before = fixture.AnchorAssigned(probe);
    CHECK(fixture.Set(targets, "anchor", goal).IsSuccess());
    CHECK(fixture.PointsAt(probe, "anchor", goal));
    CHECK(fixture.AnchorAssigned(probe) == before + 1);
    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(fixture.PointsAt(probe, "anchor", ObjectHandle{}));
    CHECK(fixture.AnchorAssigned(probe) == before + 2);
    REQUIRE(fixture.commands.Redo(fixture.Header()).IsSuccess());
    CHECK(fixture.PointsAt(probe, "anchor", goal));
    CHECK(fixture.AnchorAssigned(probe) == before + 3);
}

// 두 대상이 다른 Level에 있어도 명령 하나가 저마다 같은 객체로 풀리는 값을 쓴다. 가리키던 Actor를
// 지우면 읽기가 "풀리지 않음"이고, 비우기는 그 값도 쓴다.
TEST(EntityReference_CommandAcrossLevelsAndMissing) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    auto level = fixture.world->CreateLevel("Second");
    REQUIRE(level.IsOk());
    const ObjectHandle inside = fixture.MakeProbe();
    const ObjectHandle outside = fixture.MakeProbe(level.Value());
    const ObjectHandle goal = fixture.MakeProbe(level.Value());
    const ObjectHandle goalActor = fixture.lastActor;
    REQUIRE(!inside.IsNull() && !outside.IsNull() && !goal.IsNull());
    CHECK(editor::LevelOfReferrer(*fixture.world, outside) == level.Value());
    CHECK(editor::LevelOfReferrer(*fixture.world, goalActor) == level.Value());
    CHECK(editor::LevelOfReferrer(*fixture.world, level.Value()) == level.Value());
    CHECK(editor::LevelOfReferrer(*fixture.world, ObjectHandle{}).IsNull());

    const ObjectHandle both[] = {inside, outside};
    CHECK(fixture.Set(both, "target", goal).IsSuccess());
    CHECK(fixture.PointsAt(inside, "target", goal) && fixture.PointsAt(outside, "target", goal));

    REQUIRE(fixture.world->DestroyActor(goalActor).IsOk());
    REQUIRE(fixture.world->Settle().IsOk());
    const EntityReferenceValue missing{.isMissing = true};
    CHECK(fixture.Read(inside, "target") == missing && fixture.Read(outside, "target") == missing);
    auto cleared = fixture.Set(both, "target", ObjectHandle{});
    CHECK(cleared.IsSuccess() && cleared.outcome.written == 2);
    CHECK(fixture.PointsAt(inside, "target", ObjectHandle{}));
}

// 비우기는 화면에서 고칠 수 없는 필드도 받고 undo 하나로 돌아온다. 가리키던 Component가 없어져도
// 값의 Actor를 읽는다. 참조가 아닌 필드와 지난 revision은 거부한다.
TEST(EntityReference_ClearCommand) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe();
    const ObjectHandle goal = fixture.MakeProbe();
    const ObjectHandle goalActor = fixture.lastActor;
    REQUIRE(!probe.IsNull() && !goal.IsNull());
    auto made = fixture.world->MakeEntityRef(fixture.allocator, goal,
                                             editor::LevelOfReferrer(*fixture.world, probe));
    REQUIRE(made);
    REQUIRE(fixture.world->With<EntityReferenceProbeComponent>(
        probe, [&made](EntityReferenceProbeComponent& value) noexcept {
            return value.shown.Assign(made.Value());
        }));
    REQUIRE(fixture.PointsAt(probe, "shown", goal));

    const auto clear = [&](StringView text, uint64 revision) noexcept {
        PropertyPathBuffer path;
        CHECK(
            ParsePropertyPath(fixture.world->Objects(), fixture.world->Access(), probe, text, path)
                .IsOk());
        return fixture.commands.ClearEntityReference(fixture.Header(revision), probe, path.View());
    };
    const usize records = fixture.History().UndoCount();
    CHECK(clear("choice", AnyRevision).issue == CommandIssue::TypeMismatch);
    CHECK(clear("shown", fixture.document->Revision() + 1).status == CommandStatus::Conflict);
    CHECK(fixture.commands.ClearEntityReference(fixture.Header(), probe, PropertyPath{}).issue ==
          CommandIssue::UnknownField);
    CHECK(fixture.History().UndoCount() == records);

    CHECK(clear("shown", AnyRevision).IsSuccess());
    CHECK(fixture.PointsAt(probe, "shown", ObjectHandle{}));
    CHECK(fixture.History().UndoCount() == records + 1);
    CHECK(fixture.History().NextUndoTitle() == StringView("Clear Reference"));
    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(fixture.PointsAt(probe, "shown", goal));
    // 이미 빈 값은 기록하지 않는다.
    CHECK(clear("target", AnyRevision).IsSuccess());
    CHECK(fixture.History().UndoCount() == records);

    PropertyPathBuffer shown;
    REQUIRE(
        ParsePropertyPath(fixture.world->Objects(), fixture.world->Access(), probe, "shown", shown)
            .IsOk());
    REQUIRE(fixture.world->DestroyComponent(goal).IsOk());
    REQUIRE(fixture.world->Settle().IsOk());
    CHECK(fixture.Read(probe, "shown").isMissing);
    auto actor =
        editor::ReadReferencedActor(*fixture.world, probe, shown.View(), fixture.allocator);
    CHECK(actor && actor.Value() == goalActor);
    REQUIRE(fixture.world->DestroyActor(goalActor).IsOk());
    REQUIRE(fixture.world->Settle().IsOk());
    actor = editor::ReadReferencedActor(*fixture.world, probe, shown.View(), fixture.allocator);
    CHECK(actor && actor.Value().IsNull());
}

// 거부는 값과 기록을 그대로 둔다: 참조가 아닌 필드, 고칠 수 없는 필드, World 밖 객체, 지난
// revision, 대상 없음.
TEST(EntityReference_CommandRejections) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe();
    const ObjectHandle goal = fixture.MakeProbe();
    REQUIRE(!probe.IsNull() && !goal.IsNull());
    const ObjectHandle targets[] = {probe};
    const usize records = fixture.History().UndoCount();

    CHECK(RejectedWith(fixture.Set(targets, "choice", goal), CommandIssue::TypeMismatch,
                       ErrorCode::TypeMismatch));
    CHECK(fixture.Set(targets, "shown", goal).issue == CommandIssue::NotEditable);
    const ObjectHandle level = editor::LevelOfReferrer(*fixture.world, probe);
    REQUIRE(!level.IsNull());
    CHECK(RejectedWith(fixture.Set(targets, "target", level), CommandIssue::InvalidValue,
                       ErrorCode::InvalidArgument, 0));
    PropertyPathBuffer path;
    REQUIRE(
        ParsePropertyPath(fixture.world->Objects(), fixture.world->Access(), probe, "target", path)
            .IsOk());
    CHECK(fixture.commands.SetEntityReference(fixture.Header(), {}, path.View(), goal).issue ==
          CommandIssue::NoTargets);
    CHECK(fixture.commands.SetEntityReference(fixture.Header(), targets, PropertyPath{}, goal)
              .issue == CommandIssue::UnknownField);

    const uint64 old = fixture.document->Revision();
    CHECK(fixture.History().UndoCount() == records);
    CHECK(fixture.Set(targets, "anchor", goal).IsSuccess());
    CHECK(fixture.Set(targets, "target", goal, {}, old).status == CommandStatus::Conflict);
    CHECK(fixture.History().UndoCount() == records + 1);
    CHECK(fixture.PointsAt(probe, "target", ObjectHandle{}));
    CHECK(fixture.PointsAt(probe, "shown", ObjectHandle{}));

    // 읽기도 참조가 아닌 경로를 알린다.
    PropertyPathBuffer choice;
    REQUIRE(ParsePropertyPath(fixture.world->Objects(), fixture.world->Access(), probe, "choice",
                              choice)
                .IsOk());
    CHECK(!editor::ReadEntityReference(*fixture.world, probe, choice.View(), fixture.allocator)
               .IsOk());
}

} // namespace entity_reference_command_tests_file

#endif
