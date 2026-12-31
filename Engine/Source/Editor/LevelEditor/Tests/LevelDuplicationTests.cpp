#include "../Private/Selection/LevelDuplicateOffset.h"
#include "../Private/Selection/LevelDuplication.h"
#include "../Private/Selection/LevelDuplicationNotice.h"
#include "../Private/Viewport/LevelViewportTracker.h"

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocumentGate.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Localization/TextContext.h>
#include <Object/ClassRef.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/LevelScript.generated.h>
#include <World/LightBake/LightBakePortalComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// 레벨에서 고른 것을 복제하는 화면 쪽 시험이다(Docs/Design/RocksStrata/61-DuplicateCommand.ko.md
// 61.4절): 켜지는 조건, 복제할 수 없는 것을 빼고 진행하기, 까닭마다의 글, 옮기는 양.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace level_duplication_tests_file {

using editor::ActorDuplicateRefusal;
using editor::ActorDuplicateRefused;
using editor::CommandIssue;
using editor::CommandResult;
using editor::CommandStatus;
using editor::DuplicationRefusedText;
using editor::EditCommands;
using editor::EditDocuments;
using editor::EditorViewportType;
using editor::LevelDuplicateOffset;
using editor::LevelDuplication;
using editor::LevelDuplicationOutcome;
using editor::OutlinerActions;
using editor::OutlinerEditTarget;
using editor::WorldCommands;
using editor::WorldDocument;

namespace {

// 다른 Actor의 일부라 혼자서는 복제할 수 없는 Actor다(지형의 region과 같은 모양).
class PartActor final : public Actor {
    ROCKS_NATIVE_TYPE(PartActor, Actor, 0x7fa2c05e9d3b16c4ull, 0xb4e81d6f27a0935cull)

public:
    explicit PartActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

    bool CanBeDuplicated() const noexcept override {
        return false;
    }

    ObjectHandle OutlinerParent() const noexcept override {
        return whole;
    }

    ObjectHandle whole{};
};

// 편집 World 하나와 그 문서, 명령이다(소멸: 문서 표 해제 → 문서 → World → 등록).
struct Fixture {
    Fixture() noexcept
        : types(allocator), modules(types, allocator), documents(allocator),
          commands(allocator, documents), structure(allocator, documents) {
        registered = RegisterWorldTypes(modules).IsOk();
        auto part = RegisterNativeClass<PartActor>(types);
        registered = registered && part.IsOk();
        if (part) {
            token = part.Value();
        }

        WorldDesc desc;
        desc.name = "LevelDuplication";
        desc.context = {0x4C44554Cull, 1u};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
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
        if (started) {
            documents.Unregister(*document);
        }

        document.Reset();
        world.Reset();
        CHECK(types.Unregister(token).IsOk());
        CHECK(modules.Unregister().IsOk());
    }

    bool Start() noexcept {
        started = registered && world && document && world->Initialize().IsOk() &&
                  document->Start().IsOk() && documents.Register(*document).IsOk();
        return started;
    }

    OutlinerEditTarget Target() noexcept {
        return {.allocator = &allocator,
                .world = world.Get(),
                .document = document.Get(),
                .commands = &commands,
                .structure = &structure};
    }

    template <class T = Actor>
    ObjectHandle Spawn(StringView label, bool transient = false) noexcept {
        SpawnParams params;
        params.transient = transient;
        auto spawned = world->SpawnActor<T>(params);
        if (!spawned) {
            return {};
        }

        const ObjectHandle actor = spawned.Value();
        auto root = world->AddComponent<SceneComponent>(actor);
        if (!root) {
            return {};
        }

        auto set = world->With<Actor>(actor, [&](Actor& value) noexcept {
            auto rooted = value.SetRootComponent(root.Value());
            if (!rooted) {
                return rooted;
            }

            return value.SetLabel(label);
        });
        return set ? actor : ObjectHandle{};
    }

    bool Select(Span<const ObjectHandle> objects) noexcept {
        return commands
            .Select({.document = document->Id()},
                    {.mode = editor::SelectionMode::Replace, .handles = objects})
            .IsSuccess();
    }

    // refused를 알리는 글이 expected인지다.
    bool Tells(Span<const ActorDuplicateRefused> refused, StringView expected) noexcept {
        const Text text = DuplicationRefusedText(allocator, *world, refused);
        auto resolved = ResolveText(text, TextContextSnapshot::Source());
        return resolved && resolved.Value().value.View() == expected;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken token{};
    EditDocuments documents;
    EditCommands commands;
    WorldCommands structure;
    UniquePtr<World> world;
    UniquePtr<WorldDocument> document;
    bool registered = false;
    bool started = false;
};

} // namespace

// Actor를 골랐거나 고른 컴포넌트를 모두 복제할 수 있으면 켜진다. 레벨 스크립트가 섞이면 끈다.
// 복제할 수 없는 Actor만 골라도 켜진다(눌러서 까닭을 본다).
TEST(LevelDuplication_CanRun) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    CHECK(!LevelDuplication::CanRun({}));
    CHECK(!LevelDuplication::CanRun(fixture.Target()));
    const ObjectHandle actor = fixture.Spawn("Box");
    const ObjectHandle part = fixture.Spawn<PartActor>("Part");
    auto script = fixture.world->SetLevelScript(fixture.world->PersistentLevel(),
                                                ClassRef<LevelScript>::Of<LevelScript>());
    REQUIRE(!actor.IsNull() && !part.IsNull() && script);
    auto root = fixture.world->With<Actor>(
        actor, [](Actor& value) noexcept { return value.RootComponent(); });
    REQUIRE(root);

    const ObjectHandle one[] = {actor};
    REQUIRE(fixture.Select(one));
    CHECK(LevelDuplication::CanRun(fixture.Target()));
    CHECK(LevelDuplication::CanRunWithFolders(fixture.Target()));
    const ObjectHandle refused[] = {part};
    REQUIRE(fixture.Select(refused));
    CHECK(LevelDuplication::CanRun(fixture.Target()));
    const ObjectHandle component[] = {actor, root.Value()};
    REQUIRE(fixture.Select(component));
    CHECK(LevelDuplication::CanRun(fixture.Target()));
    CHECK(LevelDuplication::HasComponents(fixture.Target()));
    CHECK(!LevelDuplication::CanRunWithFolders(fixture.Target()));
    // 주인이 아닌 Actor를 함께 고르면 컴포넌트만 복제하지 않는다.
    const ObjectHandle withOther[] = {actor, root.Value(), fixture.Spawn("Other")};
    REQUIRE(!withOther[2].IsNull() && fixture.Select(withOther));
    CHECK(!LevelDuplication::CanRun(fixture.Target()));
    auto hidden = fixture.world->AddComponent<LightBakePortalComponent>(actor);
    REQUIRE(hidden);
    const ObjectHandle withHidden[] = {actor, root.Value(), hidden.Value()};
    REQUIRE(fixture.Select(withHidden));
    CHECK(!LevelDuplication::CanRun(fixture.Target()));
    const ObjectHandle scripted[] = {actor, script.Value()};
    REQUIRE(fixture.Select(scripted));
    CHECK(!LevelDuplication::CanRun(fixture.Target()));
    CHECK(!LevelDuplication::CanRunWithFolders(fixture.Target()));
    CHECK(!LevelDuplication::HasComponents(fixture.Target()));
    CHECK(!LevelDuplication::HasComponents({}));
}

// 컴포넌트를 골랐으면 주인이 아니라 컴포넌트를 복제한다. 자리는 옮기지 않는다. Actor만 골랐으면
// Actor를 옮겨 복제한다.
TEST(LevelDuplication_ComponentsStayInActor) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle actor = fixture.Spawn("Box");
    auto part = world.AddComponent<SceneComponent>(actor);
    REQUIRE(!actor.IsNull() && part);
    REQUIRE(world.With<SceneComponent>(part.Value(), [](SceneComponent& value) noexcept {
        return value.SetRelativeLocation(Vec3d(5.0, 0.0, 0.0));
    }));
    const auto actorCount = [&]() noexcept {
        usize count = 0;
        world.ForEachActor([&](ObjectHandle) noexcept { ++count; });
        return count;
    };
    const usize actors = actorCount();
    const ObjectHandle component[] = {actor, part.Value()};
    REQUIRE(fixture.Select(component));
    LevelDuplicationOutcome outcome(fixture.allocator);
    const Vec3d offset(10.0, 10.0, 0.0);
    REQUIRE(LevelDuplication::RunSelected(fixture.Target(), offset, outcome).IsSuccess());
    REQUIRE(outcome.sources.Size() == 1 && outcome.copies.Size() == 1);
    CHECK(outcome.sources[0] == part.Value());
    CHECK(actorCount() == actors);
    CHECK(world.GetOwningActor(outcome.copies[0]) == actor);
    REQUIRE(world.With<SceneComponent>(outcome.copies[0], [](SceneComponent& value) noexcept {
        CHECK((value.RelativeLocation() == Vec3d(5.0, 0.0, 0.0)));
    }));
    const Span<const ObjectHandle> selected = fixture.document->Selection().Elements();
    REQUIRE(selected.Size() == 2);
    CHECK(selected[0] == actor && selected[1] == outcome.copies[0]);

    const ObjectHandle one[] = {actor};
    REQUIRE(fixture.Select(one));
    REQUIRE(LevelDuplication::RunSelected(fixture.Target(), offset, outcome).IsSuccess());
    CHECK(actorCount() == actors + 1);
    CHECK(outcome.copies.Size() == 1 && world.HasActor(outcome.copies[0]));

    REQUIRE(fixture.Select({}));
    CHECK(LevelDuplication::RunSelected(fixture.Target(), offset, outcome).issue ==
          CommandIssue::NoTargets);
    CHECK(LevelDuplication::RunSelected({}, offset, outcome).issue ==
          CommandIssue::UnknownDocument);
}

// 끄는 중에 남긴 사본이 끌리는 것을 따라가지 않는지다.
TEST(LevelDuplication_CopiesStayPut) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle actor = fixture.Spawn("Box");
    auto root =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    REQUIRE(root);
    // 루트 아래로 top, middle, leaf가 차례로 붙는다.
    ObjectHandle chain[3];
    ObjectHandle parent = root.Value();
    for (ObjectHandle& link : chain) {
        auto part = world.AddComponent<SceneComponent>(actor);
        REQUIRE(part);
        REQUIRE(world.With<SceneComponent>(part.Value(), [parent](SceneComponent& value) noexcept {
            return value.AttachTo(parent, AttachmentRules::KeepRelativeTransform(), {});
        }));
        link = part.Value();
        parent = link;
    }

    const auto [top, middle, leaf] = chain;
    const auto stays = [&world](const auto&... picked) noexcept {
        const ObjectHandle components[] = {picked...};
        return LevelDuplication::CopiesStayPut(world, components);
    };
    CHECK(stays(leaf));
    CHECK(stays(top, middle, leaf));
    CHECK(stays(leaf, middle));
    CHECK(!stays(top, leaf));
    CHECK(!stays(leaf, top));
    CHECK(!stays(root.Value()));
    CHECK(!stays(root.Value(), top));
    CHECK(!stays(root.Value(), leaf));
    CHECK(!stays(ObjectHandle()));
}

// 문이 있는 문서(도는 게임의 World — 54장 STD373)에서는 구조를 바꾸지 않는다.
TEST(LevelDuplication_GameWorldIsOff) {
    class OpenGate final : public editor::EditDocumentGate {
    public:
        Result<void> Enter() noexcept override {
            return Result<void>::Success();
        }

        void Leave() noexcept override {
        }
    };

    OpenGate gate;
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle actor = fixture.Spawn("Box");
    const ObjectHandle one[] = {actor};
    REQUIRE(fixture.Select(one));
    CHECK(LevelDuplication::CanRun(fixture.Target()));
    fixture.document->SetGate(&gate);
    CHECK(!LevelDuplication::CanRun(fixture.Target()));
    fixture.document->SetGate(nullptr);
}

// 복제할 수 없는 것은 빼고 나머지를 복제해 고른다. 모두 뺐으면 아무것도 바꾸지 않는다.
TEST(LevelDuplication_SkipsRefused) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.Spawn("First");
    const ObjectHandle part = fixture.Spawn<PartActor>("Part");
    const ObjectHandle second = fixture.Spawn("Second");
    const ObjectHandle chosen[] = {second, part, first};
    REQUIRE(fixture.Select(chosen));
    const usize before = fixture.document->History().UndoCount();

    Array<ObjectHandle> actors(fixture.allocator);
    REQUIRE(LevelDuplication::SelectedActors(fixture.Target(), actors));
    CHECK(actors.Size() == 3);
    LevelDuplicationOutcome outcome(fixture.allocator);
    REQUIRE(LevelDuplication::Run(fixture.Target(), actors.View(), Vec3d(10.0, 10.0, 0.0), outcome)
                .IsSuccess());
    REQUIRE(outcome.sources.Size() == 2 && outcome.copies.Size() == 2);
    CHECK(outcome.sources[0] == second && outcome.sources[1] == first);
    REQUIRE(outcome.refused.Size() == 1);
    CHECK(outcome.refused[0].actor == part);
    CHECK(fixture.document->History().UndoCount() == before + 1);
    const Span<const ObjectHandle> selected = fixture.document->Selection().Elements();
    REQUIRE(selected.Size() == 2);
    CHECK(selected[0] == outcome.copies[0] && selected[1] == outcome.copies[1]);

    const ObjectHandle only[] = {part};
    REQUIRE(fixture.Select(only));
    const usize kept = fixture.document->History().UndoCount();
    const CommandResult none = LevelDuplication::Run(fixture.Target(), only, {}, outcome);
    CHECK(none.status == CommandStatus::Rejected && none.issue == CommandIssue::NoTargets);
    CHECK(outcome.sources.IsEmpty() && outcome.copies.IsEmpty() && outcome.refused.Size() == 1);
    CHECK(fixture.document->History().UndoCount() == kept);
    CHECK(fixture.document->Selection().Elements().Size() == 1);

    CHECK(LevelDuplication::Run({}, only, {}, outcome).issue == CommandIssue::UnknownDocument);
    CHECK(outcome.refused.IsEmpty());
    CHECK(!LevelDuplication::SelectedActors({}, actors));
}

// 까닭마다의 글이다. 여럿이면 수만 말한다.
TEST(LevelDuplication_RefusedText) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle whole = fixture.Spawn("Terrain");
    const ObjectHandle part = fixture.Spawn<PartActor>("Region");
    REQUIRE(!whole.IsNull() && !part.IsNull());
    const auto refused = [&](ActorDuplicateRefusal reason) noexcept {
        return ActorDuplicateRefused{part, reason};
    };

    CHECK(DuplicationRefusedText(fixture.allocator, *fixture.world, {}).IsEmpty());
    const ActorDuplicateRefused alone[] = {refused(ActorDuplicateRefusal::ClassRefuses)};
    CHECK(fixture.Tells(alone, "Region cannot be duplicated."));
    REQUIRE(fixture.world->With<PartActor>(
        part, [whole](PartActor& value) noexcept { value.whole = whole; }));
    CHECK(
        fixture.Tells(alone, "Region cannot be duplicated on its own. Duplicate Terrain instead."));
    const ActorDuplicateRefused prefab[] = {refused(ActorDuplicateRefusal::PrefabInstance)};
    CHECK(fixture.Tells(prefab, "Region belongs to a prefab instance and cannot be duplicated."));
    const ActorDuplicateRefused passing[] = {refused(ActorDuplicateRefusal::Transient)};
    CHECK(fixture.Tells(passing, "Region is not saved with the level and cannot be duplicated."));
    const ActorDuplicateRefused two[] = {alone[0], passing[0]};
    CHECK(fixture.Tells(two, "2 actors were not duplicated"));
}

// 화면에서 보이는 두 축으로 옮긴다. viewport가 없으면 세 축 모두다.
TEST(LevelDuplicateOffset_FollowsViewportType) {
    constexpr Vec3d Ground(10.0, 10.0, 0.0);
    constexpr Vec3d Side(10.0, 0.0, 10.0);
    constexpr Vec3d Face(0.0, 10.0, 10.0);
    CHECK((LevelDuplicateOffset(EditorViewportType::Perspective) == Ground));
    CHECK((LevelDuplicateOffset(EditorViewportType::Top) == Ground));
    CHECK((LevelDuplicateOffset(EditorViewportType::Bottom) == Ground));
    CHECK((LevelDuplicateOffset(EditorViewportType::Left) == Side));
    CHECK((LevelDuplicateOffset(EditorViewportType::Right) == Side));
    CHECK((LevelDuplicateOffset(EditorViewportType::Front) == Face));
    CHECK((LevelDuplicateOffset(EditorViewportType::Back) == Face));
    CHECK((LevelDuplicateOffset(nullptr) == Vec3d(10.0, 10.0, 10.0)));
    SystemAllocator allocator;
    const editor::LevelViewportTracker tracker(allocator);
    CHECK((LevelDuplicateOffset(&tracker) == Vec3d(10.0, 10.0, 10.0)));
}

} // namespace level_duplication_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
