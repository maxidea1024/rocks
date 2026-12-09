#include "../Private/Outliner/OutlinerActions.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Object/ModuleRegistration.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// Outliner 동작 흐름 시험이다(Docs/Design/RocksStrata/24-LevelOutliner.ko.md 24.5절 세부 11
// ST9a4a): 이름 검사(빈 이름·공백·상한·자르기), 이름 바꾸기(범위 "Rename Actor"·undo·같은 이름은
// 기록 없음·검사 거부·revision 충돌), 지우기(undo·빈 목록), 고르기, 부착 판정(자기·자손·루트 없음·
// 이미 붙음·빈 목록)과 Attach·Detach(한 범위·undo 하나·붙은 것만 떼기).
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace outliner_actions_tests_file {

using editor::ActorAttachCheck;
using editor::CommandHeader;
using editor::CommandIssue;
using editor::CommandStatus;
using editor::EditCommands;
using editor::EditDocuments;
using editor::OutlinerActions;
using editor::OutlinerEditTarget;
using editor::OutlinerLabelIssue;
using editor::WorldCommands;
using editor::WorldDocument;

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;

// 편집 World 하나와 그 문서·명령이다(소멸: 문서 표 해제 → 문서 → World → 등록).
struct Fixture {
    Fixture() noexcept
        : types(allocator), modules(types, allocator), documents(allocator),
          commands(allocator, documents), structure(allocator, documents) {
        registered = RegisterWorldTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "OutlinerActions";
        desc.context = {0x4F55544C41ull, 1u};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.kind = WorldKind::Editor;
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
        CHECK(modules.Unregister().IsOk());
    }

    bool Start() noexcept {
        if (!registered || !world || !document || !world->Initialize().IsOk() ||
            !document->Start().IsOk() || !documents.Register(*document).IsOk()) {
            return false;
        }

        started = true;
        return true;
    }

    OutlinerEditTarget Target() noexcept {
        return {.allocator = &allocator,
                .world = world.Get(),
                .document = document.Get(),
                .commands = &commands,
                .structure = &structure};
    }

    uint64 Revision() const noexcept {
        return document->Revision();
    }

    CommandHeader Header() const noexcept {
        CommandHeader header;
        header.document = document->Id();
        return header;
    }

    // label을 가진 Actor를 Spawn하고(기록 없이) root가 참이면 루트 SceneComponent를 둔다.
    ObjectHandle Spawn(StringView label, bool root = true) noexcept {
        auto spawned = world->SpawnActor<Actor>();
        if (!spawned) {
            return {};
        }

        const ObjectHandle actor = spawned.Value();
        auto named =
            world->With<Actor>(actor, [&](Actor& value) noexcept { return value.SetLabel(label); });
        if (!named) {
            return {};
        }

        if (root) {
            auto added = world->AddComponent<SceneComponent>(actor);
            if (!added) {
                return {};
            }

            auto set = world->With<Actor>(actor, [&](Actor& value) noexcept {
                return value.SetRootComponent(added.Value());
            });
            if (!set) {
                return {};
            }
        }

        return actor;
    }

    String Label(ObjectHandle actor) noexcept {
        String copy(allocator);
        (void)world->With<Actor>(
            actor, [&](Actor& value) noexcept { (void)copy.TryAssign(value.Label()); });
        return copy;
    }

    ObjectHandle ParentOf(ObjectHandle actor) noexcept {
        return editor::AttachParentActor(*world, actor);
    }

    bool IsAlive(ObjectHandle actor) noexcept {
        auto state = world->Objects().InspectLifecycle(world->Access(), actor);
        return state && state.Value() == ObjectLifecycle::Alive && !world->IsPendingDestroy(actor);
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    EditDocuments documents;
    EditCommands commands;
    WorldCommands structure;
    UniquePtr<World> world;
    UniquePtr<WorldDocument> document;
    bool registered = false;
    bool started = false;
};

} // namespace

TEST(OutlinerActions_ValidateLabel) {
    CHECK(OutlinerActions::ValidateLabel("Lamp") == OutlinerLabelIssue::None);
    CHECK(OutlinerActions::ValidateLabel("") == OutlinerLabelIssue::Empty);
    CHECK(OutlinerActions::ValidateLabel("  \t ") == OutlinerLabelIssue::Empty);
    CHECK(OutlinerActions::TrimLabel("  Lamp 01 ") == "Lamp 01");
    // 상한은 자른 뒤 byte 수다(256은 되고 257은 넘는다).
    char text[Actor::MaxLabelBytes + 3] = {};
    for (char& at : text) {
        at = 'a';
    }

    CHECK(OutlinerActions::ValidateLabel(StringView(text, Actor::MaxLabelBytes)) ==
          OutlinerLabelIssue::None);
    CHECK(OutlinerActions::ValidateLabel(StringView(text, Actor::MaxLabelBytes + 1)) ==
          OutlinerLabelIssue::TooLong);
    text[0] = ' ';
    text[Actor::MaxLabelBytes + 1] = ' ';
    CHECK(OutlinerActions::ValidateLabel(StringView(text, Actor::MaxLabelBytes + 2)) ==
          OutlinerLabelIssue::None);
}

TEST(OutlinerActions_RenameRecordsOneStep) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle actor = fixture.Spawn("Lamp");
    REQUIRE(!actor.IsNull());
    const auto target = fixture.Target();

    auto renamed = OutlinerActions::Rename(target, fixture.Revision(), actor, "  Desk Lamp ");
    REQUIRE(renamed.IsSuccess());
    CHECK(fixture.Label(actor).View() == "Desk Lamp");
    CHECK(renamed.revision == fixture.Revision());
    CHECK(fixture.document->History().UndoCount() == 1);
    CHECK(fixture.document->History().NextUndoTitle() == OutlinerActions::RenameTitle);

    // 같은 이름(자른 뒤)은 기록 없이 성공이다.
    auto same = OutlinerActions::Rename(target, fixture.Revision(), actor, "Desk Lamp ");
    CHECK(same.IsSuccess());
    CHECK(fixture.document->History().UndoCount() == 1);

    // 검사에 걸리면 거부하고 바꾸지 않는다.
    auto empty = OutlinerActions::Rename(target, fixture.Revision(), actor, "   ");
    CHECK(empty.status == CommandStatus::Rejected);
    CHECK(empty.issue == CommandIssue::InvalidValue);
    CHECK(fixture.Label(actor).View() == "Desk Lamp");

    // 화면이 본 revision이 낡았으면 Conflict이고 바꾸지 않는다.
    auto stale = OutlinerActions::Rename(target, fixture.Revision() - 1, actor, "Other");
    CHECK(stale.status == CommandStatus::Conflict);
    CHECK(fixture.Label(actor).View() == "Desk Lamp");
    CHECK(fixture.document->History().UndoCount() == 1);

    // undo 하나가 되돌린다.
    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(fixture.Label(actor).View() == "Lamp");

    // 모르는 Actor는 거부다.
    auto unknown = OutlinerActions::Rename(target, fixture.Revision(), ObjectHandle{}, "X");
    CHECK(unknown.status == CommandStatus::Rejected);
    CHECK(unknown.issue == CommandIssue::StaleTarget);

    // 다른 편집 경로(SetProperty 직접)도 상한을 넘으면 문서 규칙이 거부한다(WorldDocument).
    PropertyPathBuffer path;
    REQUIRE(
        ParsePropertyPath(fixture.world->Objects(), fixture.world->Access(), actor, "label", path)
            .IsOk());
    FieldValue value(fixture.allocator);
    value.kind = ValueKind::Utf8String;
    for (usize i = 0; i <= Actor::MaxLabelBytes; ++i) {
        REQUIRE(value.string.TryAppend("a").IsOk());
    }

    const ObjectHandle targets[] = {actor};
    CommandHeader header = fixture.Header();
    header.expectedRevision = fixture.Revision();
    auto tooLong = fixture.commands.SetProperty(header, targets, path.View(), value);
    CHECK(tooLong.status == CommandStatus::Rejected);
    CHECK(tooLong.issue == CommandIssue::DocumentRule);
    CHECK(fixture.Label(actor).View() == "Lamp");
    // 상한 안이면 쓴다.
    value.string.Clear();
    REQUIRE(value.string.TryAssign("Short").IsOk());
    header.expectedRevision = fixture.Revision();
    CHECK(fixture.commands.SetProperty(header, targets, path.View(), value).IsSuccess());
    CHECK(fixture.Label(actor).View() == "Short");
}

TEST(OutlinerActions_DeleteAndSelect) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.Spawn("First");
    const ObjectHandle second = fixture.Spawn("Second");
    const ObjectHandle kept = fixture.Spawn("Kept");
    REQUIRE(!first.IsNull() && !second.IsNull() && !kept.IsNull());
    const auto target = fixture.Target();

    const ObjectHandle chosen[] = {first, second};
    auto selected = OutlinerActions::Select(target, chosen);
    REQUIRE(selected.IsSuccess());
    CHECK(fixture.document->Selection().Count() == 2);
    CHECK(fixture.document->Selection().Contains(first));
    CHECK(fixture.document->Selection().Contains(second));

    auto none = OutlinerActions::Delete(target, fixture.Revision(), {});
    CHECK(none.status == CommandStatus::Rejected);
    CHECK(none.issue == CommandIssue::NoTargets);

    const usize before = fixture.document->History().UndoCount();
    auto deleted = OutlinerActions::Delete(target, fixture.Revision(), chosen);
    REQUIRE(deleted.IsSuccess());
    CHECK(!fixture.IsAlive(first));
    CHECK(!fixture.IsAlive(second));
    CHECK(fixture.IsAlive(kept));
    // 지운 것은 선택에서 빠진다.
    CHECK(fixture.document->Selection().Count() == 0);
    CHECK(fixture.document->History().UndoCount() == before + 1);

    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(fixture.IsAlive(first));
    CHECK(fixture.IsAlive(second));
}

TEST(OutlinerActions_AttachChecks) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle parent = fixture.Spawn("Parent");
    const ObjectHandle child = fixture.Spawn("Child");
    const ObjectHandle loose = fixture.Spawn("Loose");
    const ObjectHandle rootless = fixture.Spawn("Rootless", false);
    REQUIRE(!parent.IsNull() && !child.IsNull() && !loose.IsNull() && !rootless.IsNull());
    World& world = *fixture.world;
    const auto target = fixture.Target();

    const ObjectHandle one[] = {child};
    CHECK(OutlinerActions::CheckAttach(world, one, parent) == ActorAttachCheck::Allowed);
    CHECK(OutlinerActions::CheckAttach(world, one, child) == ActorAttachCheck::Self);
    CHECK(OutlinerActions::CheckAttach(world, {}, parent) == ActorAttachCheck::NotActor);
    CHECK(OutlinerActions::CheckAttach(world, one, rootless) == ActorAttachCheck::NoRootComponent);
    CHECK(OutlinerActions::CheckDetach(world, one) == ActorAttachCheck::NotAttached);
    REQUIRE(OutlinerActions::Attach(target, fixture.Revision(), one, parent).IsSuccess());
    CHECK(fixture.ParentOf(child) == parent);

    // 이미 붙음, 자손에 붙이기, 끄는 것 중 하나라도 거부면 전체 거부다.
    CHECK(OutlinerActions::CheckAttach(world, one, parent) == ActorAttachCheck::AlreadyAttached);
    const ObjectHandle up[] = {parent};
    CHECK(OutlinerActions::CheckAttach(world, up, child) == ActorAttachCheck::Descendant);
    const ObjectHandle mixed[] = {loose, child};
    CHECK(OutlinerActions::CheckAttach(world, mixed, parent) == ActorAttachCheck::AlreadyAttached);
    auto refused = OutlinerActions::Attach(target, fixture.Revision(), up, child);
    CHECK(refused.status == CommandStatus::Rejected);
    CHECK(refused.issue == CommandIssue::InvalidTarget);
    CHECK(fixture.ParentOf(parent).IsNull());
}

TEST(OutlinerActions_AttachAndDetachAreOneStep) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle parent = fixture.Spawn("Parent");
    const ObjectHandle first = fixture.Spawn("First");
    const ObjectHandle second = fixture.Spawn("Second");
    const ObjectHandle loose = fixture.Spawn("Loose");
    REQUIRE(!parent.IsNull() && !first.IsNull() && !second.IsNull() && !loose.IsNull());
    World& world = *fixture.world;
    const auto target = fixture.Target();
    const usize before = fixture.document->History().UndoCount();

    // 둘을 한 범위로 붙인다(undo 하나).
    const ObjectHandle both[] = {first, second};
    auto attached = OutlinerActions::Attach(target, fixture.Revision(), both, parent);
    REQUIRE(attached.IsSuccess());
    CHECK(attached.revision == fixture.Revision());
    CHECK(fixture.ParentOf(first) == parent);
    CHECK(fixture.ParentOf(second) == parent);
    CHECK(fixture.document->History().UndoCount() == before + 1);
    CHECK(fixture.document->History().NextUndoTitle() == OutlinerActions::AttachTitle);

    // 낡은 revision은 Conflict이고 아무것도 붙이지 않는다.
    const ObjectHandle third[] = {loose};
    auto stale = OutlinerActions::Attach(target, fixture.Revision() - 1, third, parent);
    CHECK(stale.status == CommandStatus::Conflict);
    CHECK(fixture.ParentOf(loose).IsNull());

    // 떼기는 붙은 것만 뗀다(붙지 않은 loose가 섞여도 된다).
    const ObjectHandle detach[] = {first, loose};
    CHECK(OutlinerActions::CheckDetach(world, detach) == ActorAttachCheck::Allowed);
    auto detached = OutlinerActions::Detach(target, fixture.Revision(), detach);
    REQUIRE(detached.IsSuccess());
    CHECK(fixture.ParentOf(first).IsNull());
    CHECK(fixture.ParentOf(second) == parent);
    CHECK(fixture.document->History().NextUndoTitle() == OutlinerActions::DetachTitle);

    // 붙은 것이 없으면 거부다.
    auto nothing = OutlinerActions::Detach(target, fixture.Revision(), third);
    CHECK(nothing.status == CommandStatus::Rejected);
    CHECK(nothing.issue == CommandIssue::InvalidTarget);

    // undo 둘이 떼기·붙이기를 하나씩 되돌린다.
    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(fixture.ParentOf(first) == parent);
    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(fixture.ParentOf(first).IsNull());
    CHECK(fixture.ParentOf(second).IsNull());
}

TEST(OutlinerActions_InvalidTargetIsRejected) {
    const OutlinerEditTarget empty{};
    const ObjectHandle none[] = {ObjectHandle{}};
    CHECK(OutlinerActions::Rename(empty, 0, ObjectHandle{}, "Name").issue ==
          CommandIssue::UnknownDocument);
    CHECK(OutlinerActions::Delete(empty, 0, none).issue == CommandIssue::UnknownDocument);
    CHECK(OutlinerActions::Select(empty, none).issue == CommandIssue::UnknownDocument);
    CHECK(OutlinerActions::Attach(empty, 0, none, ObjectHandle{}).issue ==
          CommandIssue::UnknownDocument);
    CHECK(OutlinerActions::Detach(empty, 0, none).issue == CommandIssue::UnknownDocument);
}

} // namespace outliner_actions_tests_file

#endif
