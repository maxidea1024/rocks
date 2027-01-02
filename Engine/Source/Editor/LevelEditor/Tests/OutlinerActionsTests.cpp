#include "../../EditorBackend/Tests/PlacedPrefabTestSupport.h"
#include "../Private/Outliner/OutlinerActions.h"

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssets/LevelInstanceActor.generated.h>
#include <Object/ClassRef.h>
#include <Object/ModuleRegistration.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/TypeRegistry.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/LevelScript.generated.h>
#include <World/Lights/PointLight.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Actors/VirtualTextureVolume.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

// Outliner 동작 흐름 시험이다(Docs/Design/RocksStrata/24-LevelOutliner.ko.md 24.5절 세부 11
// ST9a4a): 이름 검사(빈 이름·공백·상한·자르기), 이름 바꾸기(범위 "Rename Actor"·undo·같은 이름은
// 기록 없음·검사 거부·revision 충돌), 지우기(undo·빈 목록), 고르기, 부착 판정(자기·자손·루트 없음·
// 이미 붙음·빈 목록)과 Attach·Detach(한 범위·undo 하나·붙은 것만 떼기). 배치(36장 36.3절 15
// PA2b): PlaceActor(범위 "Create Actor"·선택·Empty Actor 루트·위치·undo 하나·Tryout·빈
// 이름·revision 충돌·중간 실패 취소·열린 레벨 없음). Attach To 후보(36.3절 19 PA4b — 레벨·파괴
// 대기· 부착 판정 제외, 이름 순·같으면 handle 순, 빈 label은 타입 이름, filter 대소문자 무시).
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
using editor::OutlinerAssetPlacement;
using editor::OutlinerEditTarget;
using editor::OutlinerLabelIssue;
using editor::WorldCommands;
using editor::WorldDocument;

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;

// 편집 World 하나와 그 문서·명령이다(소멸: 문서 표 해제 → 문서 → World → 등록). meshActors면
// StaticMeshActor가 있는 WorldIntegration 타입도 등록한다(36.3절 24 PlaceAssetActors).
struct Fixture {
    explicit Fixture(bool meshActors = false) noexcept
        : types(allocator), modules(types, allocator), documents(allocator),
          commands(allocator, documents), structure(allocator, documents) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     (!meshActors || (RegisterWorldIntegrationTypes(modules).IsOk() &&
                                      RegisterLevelAssetsTypes(modules).IsOk()));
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

// 레벨에 놓은 prefab 인스턴스는 붙이지도 떼지도 않는다(Docs/Design/Prefab 16.45.16절). 붙은 보통
// Actor와 섞어도 전체를 거부한다.
TEST(OutlinerActions_PlacedPrefabStaysAttached) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle parent = fixture.Spawn("Parent");
    const ObjectHandle child = fixture.Spawn("Child");
    const ObjectHandle placed = fixture.Spawn("Placed");
    REQUIRE(!parent.IsNull() && !child.IsNull() && !placed.IsNull());
    World& world = *fixture.world;
    const auto target = fixture.Target();
    const ObjectHandle one[] = {child};
    REQUIRE(OutlinerActions::Attach(target, fixture.Revision(), one, parent).IsSuccess());
    placed_prefab_test::PlacedPrefabMark mark(world);
    REQUIRE(mark.Place(placed));

    const ObjectHandle placedOnly[] = {placed};
    const ObjectHandle mixed[] = {child, placed};
    CHECK(OutlinerActions::CheckAttach(world, placedOnly, parent) ==
          ActorAttachCheck::PlacedPrefab);
    CHECK(OutlinerActions::CheckAttach(world, one, placed) == ActorAttachCheck::PlacedPrefab);
    CHECK(OutlinerActions::CheckDetach(world, mixed) == ActorAttachCheck::PlacedPrefab);

    const uint64 revision = fixture.Revision();
    const auto attached = OutlinerActions::Attach(target, revision, placedOnly, parent);
    CHECK(attached.status == CommandStatus::Rejected);
    CHECK(attached.issue == CommandIssue::PlacedPrefabAttachment);
    const auto detached = OutlinerActions::Detach(target, revision, mixed);
    CHECK(detached.status == CommandStatus::Rejected);
    CHECK(detached.issue == CommandIssue::PlacedPrefabAttachment);
    CHECK(fixture.Revision() == revision && fixture.ParentOf(child) == parent);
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

// 레벨 스크립트는 Actor 명령의 대상이 아니다: 레벨 Actor 판정, 붙일 부모 후보(루트가 생겨도), 이름
// 바꾸기, 지우기.
TEST(OutlinerActions_LevelScriptIsNotALevelActor) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle level = world.PersistentLevel();
    const ObjectHandle mover = fixture.Spawn("Mover");
    auto made = world.SetLevelScript(level, ClassRef<LevelScript>::Of<LevelScript>());
    REQUIRE(!mover.IsNull() && made);
    const ObjectHandle script = made.Value();
    auto root = world.AddComponent<SceneComponent>(script);
    REQUIRE(root);
    REQUIRE(world.With<Actor>(
        script, [&](Actor& value) noexcept { return value.SetRootComponent(root.Value()); }));
    CHECK(OutlinerActions::IsHiddenActor(world, script));
    CHECK(!OutlinerActions::IsLevelActor(world, level, script));
    CHECK(OutlinerActions::IsLevelActor(world, level, mover));

    Array<editor::OutlinerAttachCandidate> out(fixture.allocator);
    const ObjectHandle one[] = {mover};
    REQUIRE(OutlinerActions::AttachCandidates(fixture.allocator, world, level, one, {}, out));
    CHECK(out.IsEmpty());

    const ObjectHandle scripts[] = {script};
    CHECK(!OutlinerActions::Rename(fixture.Target(), fixture.Revision(), script, "Renamed")
               .IsSuccess());
    CHECK(fixture.Label(script).View() == "LevelScript");
    CHECK(!OutlinerActions::Delete(fixture.Target(), fixture.Revision(), scripts).IsSuccess());
    CHECK(world.GetLevelScript(level) == script);
    // 고르는 것은 된다(Details가 값을 편집한다).
    REQUIRE(OutlinerActions::Select(fixture.Target(), scripts).IsSuccess());
    CHECK(fixture.document->Selection().Contains(script));
}

// Attach To 후보다(36장 36.3절 19 — UE IsAttachableActor: CanParentActors·이미 붙음 제외).
TEST(OutlinerActions_AttachCandidates) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle mover = fixture.Spawn("Mover");
    const ObjectHandle charlie = fixture.Spawn("Charlie");
    const ObjectHandle upper = fixture.Spawn("Bravo");
    const ObjectHandle lower = fixture.Spawn("bravo");
    const ObjectHandle twin = fixture.Spawn("Bravo");
    const ObjectHandle alpha = fixture.Spawn("alpha");
    const ObjectHandle rootless = fixture.Spawn("Rootless", false);
    const ObjectHandle doomed = fixture.Spawn("Doomed");
    auto unnamed = world.SpawnActor<PointLight>();
    REQUIRE(!mover.IsNull() && !charlie.IsNull() && !upper.IsNull() && !lower.IsNull());
    REQUIRE(!twin.IsNull());
    REQUIRE(!alpha.IsNull() && !rootless.IsNull() && !doomed.IsNull() && unnamed);
    REQUIRE(world.DestroyActor(doomed));
    auto sublevel = world.CreateLevel("AttachSubLevel");
    REQUIRE(sublevel);
    auto target = fixture.Target();
    target.level = sublevel.Value();
    auto elsewhere =
        OutlinerActions::PlaceActor(target, fixture.Revision(), ObjectTypeIdOf<PointLight>(),
                                    "PointLight", Vec3d::Zero(), false);
    REQUIRE(elsewhere.IsSuccess());
    const ObjectHandle level = world.PersistentLevel();

    // 자기·루트 없음·파괴 대기·다른 레벨은 빠지고, 화면 언어의 이름 순이다(글자가 같으면
    // 소문자가 먼저). 이름이 같으면 handle 순이다.
    // label 없는 PointLight는 Outliner 행처럼 타입 이름으로 보인다.
    Array<editor::OutlinerAttachCandidate> out(fixture.allocator);
    const ObjectHandle one[] = {mover};
    REQUIRE(OutlinerActions::AttachCandidates(fixture.allocator, world, level, one, {}, out));
    REQUIRE(out.Size() == 6);
    CHECK(out[0].actor == alpha);
    CHECK(out[0].name.View() == "alpha");
    CHECK(out[0].type == ObjectTypeIdOf<Actor>());
    const bool upperFirst = ObjectHandleLess(upper, twin);
    CHECK(out[1].actor == lower);
    CHECK(out[2].actor == (upperFirst ? upper : twin));
    CHECK(out[3].actor == (upperFirst ? twin : upper));
    CHECK(out[4].actor == charlie);
    CHECK(out[5].actor == unnamed.Value());
    CHECK(EqualsIgnoringAsciiCase(out[5].name.View(), "PointLight"));
    CHECK(out[5].type == ObjectTypeIdOf<PointLight>());

    // 빈 level은 영구 Level이고, 하위 레벨을 대상으로 하면 그 레벨 Actor만이다.
    Array<editor::OutlinerAttachCandidate> other(fixture.allocator);
    REQUIRE(OutlinerActions::AttachCandidates(fixture.allocator, world, {}, one, {}, other));
    REQUIRE(other.Size() == out.Size());
    for (usize at = 0; at < other.Size(); ++at) {
        CHECK(other[at].actor == out[at].actor);
    }

    REQUIRE(OutlinerActions::AttachCandidates(fixture.allocator, world, sublevel.Value(), one, {},
                                              other));
    REQUIRE(other.Size() == 1);
    CHECK(other[0].actor == elsewhere.created);
    CHECK(OutlinerActions::IsLevelActor(world, {}, mover));
    CHECK(!OutlinerActions::IsLevelActor(world, sublevel.Value(), mover));
    CHECK(!OutlinerActions::IsLevelActor(world, level, doomed));
    CHECK(!OutlinerActions::IsLevelActor(world, level, {}));

    // filter는 보이는 이름의 부분 문자열이다(ASCII 대소문자 무시). 맞는 것이 없으면 빈 목록이다.
    REQUIRE(OutlinerActions::AttachCandidates(fixture.allocator, world, level, one, "AV", out));
    REQUIRE(out.Size() == 3);
    CHECK(EqualsIgnoringAsciiCase(out[0].name.View(), "bravo"));
    CHECK(EqualsIgnoringAsciiCase(out[1].name.View(), "bravo"));
    CHECK(EqualsIgnoringAsciiCase(out[2].name.View(), "bravo"));
    REQUIRE(OutlinerActions::AttachCandidates(fixture.allocator, world, level, one, "light", out));
    REQUIRE(out.Size() == 1);
    CHECK(out[0].actor == unnamed.Value());
    REQUIRE(OutlinerActions::AttachCandidates(fixture.allocator, world, level, one, "zzz", out));
    CHECK(out.IsEmpty());

    // 붙은 뒤에는 그 부모(이미 붙음)가 빠지고, 부모를 고르면 자손이 빠진다.
    REQUIRE(OutlinerActions::Attach(fixture.Target(), fixture.Revision(), one, alpha).IsSuccess());
    REQUIRE(OutlinerActions::AttachCandidates(fixture.allocator, world, level, one, {}, out));
    REQUIRE(out.Size() == 5);
    CHECK(out[0].actor != alpha);
    const ObjectHandle parent[] = {alpha};
    REQUIRE(OutlinerActions::AttachCandidates(fixture.allocator, world, level, parent, {}, out));
    for (const auto& candidate : out) {
        CHECK(candidate.actor != mover);
        CHECK(candidate.actor != alpha);
    }

    CHECK(out.Size() == 5);

    // 여럿을 고르면 모두에게 허용인 것만이다. 고른 것이 없으면 후보도 없다(먼저 비운다).
    const ObjectHandle two[] = {charlie, upper};
    REQUIRE(OutlinerActions::AttachCandidates(fixture.allocator, world, level, two, {}, out));
    for (const auto& candidate : out) {
        CHECK(candidate.actor != charlie);
        CHECK(candidate.actor != upper);
    }

    CHECK(out.Size() == 5);
    REQUIRE(OutlinerActions::AttachCandidates(fixture.allocator, world, level, {}, {}, out));
    CHECK(out.IsEmpty());

    // Static 루트는 Static 루트 아래에만 붙는다(Movable·Stationary 부모는 Mobility 거부).
    const ObjectHandle ground = fixture.Spawn("Ground");
    const ObjectHandle pillar = fixture.Spawn("Pillar");
    REQUIRE(!ground.IsNull() && !pillar.IsNull());
    const ObjectHandle statics[] = {ground, pillar};
    for (const ObjectHandle actor : statics) {
        auto root =
            world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
        REQUIRE(root);
        REQUIRE(world.With<SceneComponent>(root.Value(), [](SceneComponent& value) noexcept {
            value.SetMobility(ComponentMobility::Static);
        }));
    }

    const ObjectHandle fixed[] = {pillar};
    REQUIRE(OutlinerActions::AttachCandidates(fixture.allocator, world, level, fixed, {}, out));
    REQUIRE(out.Size() == 1);
    CHECK(out[0].actor == ground);
}

// 대상 레벨이 있으면 새 Actor를 그 레벨에 두고, 비면 영구 Level이다(36장 36.3절 17 — 열린 레벨).
TEST(OutlinerActions_PlaceActorUsesTargetLevel) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    auto level = fixture.world->CreateLevel("PlacementSubLevel");
    REQUIRE(level);
    auto target = fixture.Target();
    target.level = level.Value();
    auto placed =
        OutlinerActions::PlaceActor(target, fixture.Revision(), ObjectTypeIdOf<PointLight>(),
                                    "PointLight", Vec3d::Zero(), false);
    REQUIRE(placed.IsSuccess());
    auto owner = fixture.world->GetActorLevel(placed.created);
    CHECK(owner && owner.Value() == level.Value());

    auto persistent = OutlinerActions::PlaceActor(fixture.Target(), fixture.Revision(),
                                                  ObjectTypeIdOf<PointLight>(), "PointLight",
                                                  Vec3d::Zero(), false);
    REQUIRE(persistent.IsSuccess());
    auto other = fixture.world->GetActorLevel(persistent.created);
    CHECK(other && other.Value() != level.Value());
}

TEST(OutlinerActions_PlaceActorRecordsOneStep) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(!fixture.Spawn("PointLight").IsNull());
    const auto target = fixture.Target();
    const usize before = fixture.document->History().UndoCount();

    // 겹치는 label은 뒤에 숫자를 붙이고, 새 Actor 하나만 고른다.
    auto placed =
        OutlinerActions::PlaceActor(target, fixture.Revision(), ObjectTypeIdOf<PointLight>(),
                                    "PointLight", Vec3d::Zero(), false);
    REQUIRE(placed.IsSuccess());
    const ObjectHandle light = placed.created;
    REQUIRE(!light.IsNull());
    CHECK(fixture.IsAlive(light));
    CHECK(fixture.Label(light).View() == "PointLight2");
    CHECK(placed.revision == fixture.Revision());
    CHECK(fixture.document->Selection().Count() == 1);
    CHECK(fixture.document->Selection().Contains(light));
    CHECK(fixture.document->History().UndoCount() == before + 1);
    CHECK(fixture.document->History().NextUndoTitle() == OutlinerActions::PlaceTitle);

    // Empty Actor는 루트 SceneComponent와 함께다(UE UActorFactoryEmptyActor).
    auto empty = OutlinerActions::PlaceActor(target, fixture.Revision(), ObjectTypeIdOf<Actor>(),
                                             "Actor", Vec3d::Zero(), false);
    REQUIRE(empty.IsSuccess());
    const ObjectHandle actor = empty.created;
    REQUIRE(!actor.IsNull());
    CHECK(fixture.Label(actor).View() == "Actor");
    auto root = fixture.world->With<Actor>(
        actor, [](Actor& value) noexcept { return value.RootComponent(); });
    REQUIRE(root);
    CHECK(!root.Value().IsNull());
    CHECK(fixture.document->Selection().Count() == 1);
    CHECK(fixture.document->Selection().Contains(actor));
    CHECK(fixture.document->History().UndoCount() == before + 2);

    // undo 하나가 Actor·Component·label을 함께 되돌린다.
    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(!fixture.IsAlive(actor));
    CHECK(fixture.IsAlive(light));
    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(!fixture.IsAlive(light));
    CHECK(fixture.document->History().UndoCount() == before);
}

// 정적 메시 Actor 배치다(36.3절 24 STD230 — UE UActorFactoryBasicShape): 루트 StaticMeshComponent
// staticMesh에 메시를 쓰고, label은 받은 이름(겹치면 숫자), undo 하나가 모두 되돌린다. 빈 메시·
// 메시 필드가 없는 루트(SceneComponent 루트의 Actor)는 거부한다.
TEST(OutlinerActions_PlaceAssetActorsWritesRootField) {
    Fixture fixture(true);
    REQUIRE(fixture.Start());
    const auto target = fixture.Target();
    const usize before = fixture.document->History().UndoCount();
    const AssetId cube{Guid{0xC195DD6C2E09400Cull, 0x83B1218178B627D1ull}};
    const AssetId ball{Guid{0x9F2DAAB65B0C4E2Eull, 0x8FCB8653934FEC46ull}};
    const auto meshOf = [&fixture](ObjectHandle actor) noexcept {
        auto root = fixture.world->With<Actor>(
            actor, [](Actor& value) noexcept { return value.RootComponent(); });
        if (!root || root.Value().IsNull()) {
            return AssetId{};
        }

        auto mesh = fixture.world->With<StaticMeshComponent>(
            root.Value(),
            [](StaticMeshComponent& value) noexcept { return value.GetStaticMesh().asset; });
        return mesh ? mesh.Value() : AssetId{};
    };

    const OutlinerAssetPlacement cubes[] = {{.actor = ObjectTypeIdOf<StaticMeshActor>(),
                                             .rootField = "staticMesh",
                                             .labelBase = "Cube",
                                             .asset = cube}};
    auto placed = OutlinerActions::PlaceAssetActors(target, fixture.Revision(), cubes,
                                                    Vec3d(10.0, 20.0, 30.0), false);
    REQUIRE(placed.IsSuccess());
    CHECK(meshOf(placed.created) == cube);
    CHECK(fixture.Label(placed.created).View() == "Cube");
    CHECK(fixture.document->Selection().Contains(placed.created));
    CHECK(fixture.document->History().UndoCount() == before + 1);
    CHECK(fixture.document->History().NextUndoTitle() == OutlinerActions::PlaceTitle);

    auto second =
        OutlinerActions::PlaceAssetActors(target, fixture.Revision(), cubes, Vec3d::Zero(), false);
    REQUIRE(second.IsSuccess());
    CHECK(fixture.Label(second.created).View() == "Cube2");

    // undo 하나가 Actor·메시·label을 함께 되돌린다.
    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(!fixture.IsAlive(second.created));
    CHECK(fixture.IsAlive(placed.created));
    CHECK(fixture.document->History().UndoCount() == before + 1);

    // 빈 메시는 InvalidValue이고 아무것도 만들지 않는다(빈 StaticMeshActor로 바꾸지 않는다).
    const OutlinerAssetPlacement noAsset[] = {{.actor = ObjectTypeIdOf<StaticMeshActor>(),
                                               .rootField = "staticMesh",
                                               .labelBase = "Cube"}};
    auto empty = OutlinerActions::PlaceAssetActors(target, fixture.Revision(), noAsset,
                                                   Vec3d::Zero(), false);
    CHECK(empty.status == CommandStatus::Rejected);
    CHECK(empty.issue == CommandIssue::InvalidValue);

    // 루트에 staticMesh가 없는 타입은 UnknownField로 범위를 취소한다(Actor가 남지 않는다).
    const OutlinerAssetPlacement wrongRoot[] = {{.actor = ObjectTypeIdOf<PointLight>(),
                                                 .rootField = "staticMesh",
                                                 .labelBase = "Light",
                                                 .asset = cube}};
    auto rootless = OutlinerActions::PlaceAssetActors(target, fixture.Revision(), wrongRoot,
                                                      Vec3d::Zero(), false);
    CHECK(rootless.status == CommandStatus::Rejected);
    CHECK(rootless.issue == CommandIssue::UnknownField);
    CHECK(fixture.document->History().UndoCount() == before + 1);

    // Actor 자신의 필드라고 하면 루트의 필드를 보지 않는다.
    const OutlinerAssetPlacement onActor[] = {{.actor = ObjectTypeIdOf<StaticMeshActor>(),
                                               .rootField = "staticMesh",
                                               .isActorField = true,
                                               .labelBase = "Cube",
                                               .asset = cube}};
    auto misplaced = OutlinerActions::PlaceAssetActors(target, fixture.Revision(), onActor,
                                                       Vec3d::Zero(), false);
    CHECK(misplaced.status == CommandStatus::Rejected);
    CHECK(misplaced.issue == CommandIssue::UnknownField);
    CHECK(fixture.document->History().UndoCount() == before + 1);
    const OutlinerAssetPlacement levels[] = {{.actor = ObjectTypeIdOf<LevelInstanceActor>(),
                                              .rootField = "level",
                                              .isActorField = true,
                                              .labelBase = "House",
                                              .asset = ball}};
    auto house =
        OutlinerActions::PlaceAssetActors(target, fixture.Revision(), levels, Vec3d::Zero(), false);
    REQUIRE(house.IsSuccess());
    auto shownLevel = fixture.world->With<LevelInstanceActor>(
        house.created, [](const LevelInstanceActor& value) noexcept { return value.level.asset; });
    CHECK(shownLevel && shownLevel.Value() == ball);
    CHECK(fixture.document->History().UndoCount() == before + 2);
    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(!fixture.IsAlive(house.created));

    // 여럿이면 같은 자리에 차례로 놓고 모두 고르며, 기록은 준 제목 하나다(42.10절 5).
    const OutlinerAssetPlacement pair[] = {{.actor = ObjectTypeIdOf<StaticMeshActor>(),
                                            .rootField = "staticMesh",
                                            .labelBase = "Cube",
                                            .asset = cube},
                                           {.actor = ObjectTypeIdOf<StaticMeshActor>(),
                                            .rootField = "staticMesh",
                                            .labelBase = "Ball",
                                            .asset = ball}};
    auto both = OutlinerActions::PlaceAssetActors(
        target, fixture.Revision(), pair, Vec3d(5.0, 0.0, 0.0), false, OutlinerActions::DropTitle);
    REQUIRE(both.IsSuccess());
    REQUIRE(fixture.document->Selection().Count() == 2);
    const ObjectHandle first = fixture.document->Selection().Elements()[0];
    CHECK(fixture.document->Selection().Elements()[1] == both.created);
    CHECK(fixture.Label(first).View() == "Cube2");
    CHECK(fixture.Label(both.created).View() == "Ball");
    CHECK(meshOf(first) == cube && meshOf(both.created) == ball);
    CHECK(fixture.document->History().UndoCount() == before + 2);
    CHECK(fixture.document->History().NextUndoTitle() == OutlinerActions::DropTitle);
    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(!fixture.IsAlive(first) && !fixture.IsAlive(both.created));

    // 둘째가 실패하면 첫째도 남지 않고 선택도 그대로다.
    const auto countActors = [&fixture]() noexcept {
        usize count = 0;
        fixture.world->ForEachActor([&count](ObjectHandle) noexcept { ++count; });
        return count;
    };
    const usize actors = countActors();
    const uint64 selection = fixture.document->Selection().Serial();
    const OutlinerAssetPlacement half[] = {pair[0], wrongRoot[0]};
    auto failed =
        OutlinerActions::PlaceAssetActors(target, fixture.Revision(), half, Vec3d::Zero(), false);
    CHECK(failed.status == CommandStatus::Rejected);
    CHECK(failed.issue == CommandIssue::UnknownField);
    CHECK(countActors() == actors);
    CHECK(fixture.document->Selection().Serial() == selection);

    // 항목이 없으면 NoTargets, 필드 이름이 비면 InvalidValue다.
    CHECK(OutlinerActions::PlaceAssetActors(target, fixture.Revision(), {}, Vec3d::Zero(), false)
              .issue == CommandIssue::NoTargets);
    const OutlinerAssetPlacement noField[] = {
        {.actor = ObjectTypeIdOf<StaticMeshActor>(), .labelBase = "Cube", .asset = cube}};
    CHECK(
        OutlinerActions::PlaceAssetActors(target, fixture.Revision(), noField, Vec3d::Zero(), false)
            .issue == CommandIssue::InvalidValue);
}

// 배치 위치다(RocksStrata 37.12절 8): 일반 타입은 Spawn transform, Empty Actor는 루트를 더한 뒤
// 같은 범위에서 상대 위치를 쓴다(undo 하나).
TEST(OutlinerActions_PlaceActorUsesLocation) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const auto target = fixture.Target();
    const usize before = fixture.document->History().UndoCount();
    const Vec3d at(120.0, -40.0, 75.5);
    const auto locationOf = [&fixture](ObjectHandle actor) noexcept {
        auto root = fixture.world->With<Actor>(
            actor, [](Actor& value) noexcept { return value.RootComponent(); });
        if (!root || root.Value().IsNull()) {
            return Vec3d(-1.0, -1.0, -1.0);
        }

        auto location = fixture.world->With<SceneComponent>(
            root.Value(), [](SceneComponent& value) noexcept { return value.WorldLocation(); });
        return location ? location.Value() : Vec3d(-1.0, -1.0, -1.0);
    };

    auto light = OutlinerActions::PlaceActor(target, fixture.Revision(),
                                             ObjectTypeIdOf<PointLight>(), "PointLight", at, false);
    REQUIRE(light.IsSuccess());
    CHECK(locationOf(light.created) == at);

    auto empty = OutlinerActions::PlaceActor(target, fixture.Revision(), ObjectTypeIdOf<Actor>(),
                                             "Actor", at, false);
    REQUIRE(empty.IsSuccess());
    CHECK(locationOf(empty.created) == at);
    CHECK(fixture.document->History().UndoCount() == before + 2);

    // undo 하나가 Empty Actor(루트·위치·label)를 모두 되돌린다.
    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(!fixture.IsAlive(empty.created));
    CHECK(fixture.IsAlive(light.created));

    // 유한하지 않은 위치는 InvalidValue이고 아무것도 만들지 않는다.
    const double nan = platform::PlatformMath::QuietNaN<double>();
    auto invalid =
        OutlinerActions::PlaceActor(target, fixture.Revision(), ObjectTypeIdOf<PointLight>(),
                                    "PointLight", Vec3d(nan, 0.0, 0.0), false);
    CHECK(invalid.status == CommandStatus::Rejected);
    CHECK(invalid.issue == CommandIssue::InvalidValue);
    CHECK(fixture.document->History().UndoCount() == before + 1);
}

// 타입마다의 처음 배율이다(36.3절 26 — 놓기만 쓰고 클래스의 기본값은 그대로다).
TEST(OutlinerActions_PlaceActorInitialScale) {
    Fixture fixture(true);
    REQUIRE(fixture.Start());
    const auto scaleOf = [&fixture](ObjectHandle actor) noexcept {
        auto root = fixture.world->With<Actor>(
            actor, [](Actor& value) noexcept { return value.RootComponent(); });
        auto scale = root ? fixture.world->With<SceneComponent>(
                                root.Value(),
                                [](SceneComponent& value) noexcept { return value.WorldScale3D(); })
                          : Result<Vec3d>::Failure(root.Error());
        return scale ? scale.Value() : Vec3d::Zero();
    };

    const Vec3d at(120.0, -40.0, 75.5);
    auto volume = OutlinerActions::PlaceActor(fixture.Target(), fixture.Revision(),
                                              ObjectTypeIdOf<VirtualTextureVolume>(),
                                              "VirtualTextureVolume", at, false);
    REQUIRE(volume.IsSuccess());
    CHECK(scaleOf(volume.created) == Vec3d(100.0, 100.0, 1.0));

    auto light = OutlinerActions::PlaceActor(fixture.Target(), fixture.Revision(),
                                             ObjectTypeIdOf<PointLight>(), "PointLight", at, false);
    REQUIRE(light.IsSuccess());
    CHECK(scaleOf(light.created) == Vec3d::One());

    auto spawned = fixture.world->SpawnActor<VirtualTextureVolume>();
    REQUIRE(spawned);
    CHECK(scaleOf(spawned.Value()) == Vec3d::One());
}

TEST(OutlinerActions_PlaceActorRejects) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const auto target = fixture.Target();
    const usize before = fixture.document->History().UndoCount();

    // Tryout 동안은 배치하지 않는다.
    auto tryout =
        OutlinerActions::PlaceActor(target, fixture.Revision(), ObjectTypeIdOf<PointLight>(),
                                    "PointLight", Vec3d::Zero(), true);
    CHECK(tryout.status == CommandStatus::Rejected);
    CHECK(tryout.issue == CommandIssue::NotPermitted);

    // 빈 타입 이름은 label을 만들 수 없다.
    auto unnamed = OutlinerActions::PlaceActor(
        target, fixture.Revision(), ObjectTypeIdOf<PointLight>(), "", Vec3d::Zero(), false);
    CHECK(unnamed.status == CommandStatus::Rejected);
    CHECK(unnamed.issue == CommandIssue::InvalidValue);

    // 낡은 revision은 Conflict이고 아무것도 만들지 않는다.
    auto first =
        OutlinerActions::PlaceActor(target, fixture.Revision(), ObjectTypeIdOf<PointLight>(),
                                    "PointLight", Vec3d::Zero(), false);
    REQUIRE(first.IsSuccess());
    auto stale =
        OutlinerActions::PlaceActor(target, fixture.Revision() - 1, ObjectTypeIdOf<PointLight>(),
                                    "PointLight", Vec3d::Zero(), false);
    CHECK(stale.status == CommandStatus::Conflict);
    CHECK(stale.created.IsNull());
    CHECK(fixture.document->History().UndoCount() == before + 1);

    // 중간 명령이 실패하면(Actor가 아닌 타입) 범위를 취소한다: 기록이 늘지 않고 범위가 닫혀 다음
    // 배치가 된다.
    auto wrong =
        OutlinerActions::PlaceActor(target, fixture.Revision(), ObjectTypeIdOf<SceneComponent>(),
                                    "SceneComponent", Vec3d::Zero(), false);
    CHECK(!wrong.IsSuccess());
    CHECK(wrong.created.IsNull());
    CHECK(fixture.document->History().UndoCount() == before + 1);
    auto after =
        OutlinerActions::PlaceActor(target, fixture.Revision(), ObjectTypeIdOf<PointLight>(),
                                    "PointLight", Vec3d::Zero(), false);
    REQUIRE(after.IsSuccess());
    CHECK(fixture.Label(after.created).View() == "PointLight2");
    CHECK(fixture.document->History().UndoCount() == before + 2);

    // 열린 레벨이 없으면 UnknownDocument다.
    const OutlinerEditTarget none{};
    CHECK(
        OutlinerActions::PlaceActor(none, 0, ObjectTypeIdOf<Actor>(), "Actor", Vec3d::Zero(), false)
            .issue == CommandIssue::UnknownDocument);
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
