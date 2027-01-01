#include "../Private/Outliner/OutlinerActions.h"
#include "../Private/Outliner/OutlinerModel.h"
#include "../Private/Selection/LevelSelection.h"

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ClassRef.h>
#include <Object/ModuleRegistration.h>
#include <Object/NativeClass.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/LevelScript.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// Outliner 모델 시험이다(Docs/Design/RocksStrata/24-LevelOutliner.ko.md 24.6절 ST9a3): 루트 부착
// 계층(다른 레벨·부모 없음은 뿌리), Actor가 정한 부모(세부 13), Item Label 정렬(대소문자
// 무시·오름·내림·같은 값은 Spawn 순)과 Type 정렬, 거르기(맞는 항목의 조상이 든다·수), 다시 만들기
// 뒤 키 안정(0 아님·유일·파괴 대기 빠짐), 빈 label은 타입 이름, 레벨 없음, World 줄
// 마커(41장 41.4절 1 — 키 겹침 없음·거르기 중 남음·항목 타입), 레벨 스크립트
// 항목(LevelScript 11.10절), Actor 폴더(46.5절 — 먼저 정렬·부모 Actor가 폴더보다
// 먼저·거르기·수·키·눈·안의 것).
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace outliner_model_tests_file {

using editor::ActorAttachCheck;
using editor::LevelSelection;
using editor::LevelSelectionKind;
using editor::OutlinerActions;
using editor::OutlinerItem;
using editor::OutlinerModel;
using editor::OutlinerNoItem;
using editor::OutlinerSortColumn;

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;
// World 줄 이름으로 넘기는 레벨 이름이다(41장 41.4절 1).
constexpr StringView OutlinerTestLevelName = "Main";

// Type 열 정렬을 보는 두 번째 Actor 타입이다.
class OutlinerLampActor final : public Actor {
    ROCKS_NATIVE_TYPE(OutlinerLampActor, Actor, 0x4f1c7a92e06b3d58ull, 0xb83e05d1a2c94f67ull)

public:
    explicit OutlinerLampActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

// 부착이 아닌 부모를 정하는 Actor다.
class OutlinerPartActor final : public Actor {
    ROCKS_NATIVE_TYPE(OutlinerPartActor, Actor, 0x6a1f83c05d7e4b29ull, 0x9c24e7b1f0685a3dull)

public:
    explicit OutlinerPartActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

    ObjectHandle OutlinerParent() const noexcept override {
        return whole;
    }

    ObjectHandle whole{};
};

// 엔진이 만들어 사용자에게 보이지 않는 Actor다.
class OutlinerGeneratedActor final : public Actor {
    ROCKS_NATIVE_TYPE(OutlinerGeneratedActor, Actor, 0x1d7be04c93a65f82ull, 0x85f3a96c0e1d7b24ull)

public:
    explicit OutlinerGeneratedActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

    bool IsListedInOutliner() const noexcept override {
        return false;
    }
};

// 편집 World 하나다(소멸: World → 등록).
struct Fixture {
    explicit Fixture(WorldKind kind = WorldKind::Editor) noexcept
        : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk();
        auto token = RegisterNativeClass<OutlinerLampActor>(types);
        registered = registered && token.IsOk();
        if (token) {
            lampToken = token.Value();
            hasLampToken = true;
        }

        auto part = RegisterNativeClass<OutlinerPartActor>(types);
        registered = registered && part.IsOk();
        if (part) {
            partToken = part.Value();
            hasPartToken = true;
        }

        auto generated = RegisterNativeClass<OutlinerGeneratedActor>(types);
        registered = registered && generated.IsOk();
        if (generated) {
            generatedToken = generated.Value();
            hasGeneratedToken = true;
        }

        WorldDesc desc;
        desc.name = "OutlinerModel";
        desc.context = {0x4F55544C4E52ull, 1u};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.kind = kind;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~Fixture() {
        world.Reset();
        if (hasLampToken) {
            CHECK(types.Unregister(lampToken).IsOk());
        }

        if (hasPartToken) {
            CHECK(types.Unregister(partToken).IsOk());
        }

        if (hasGeneratedToken) {
            CHECK(types.Unregister(generatedToken).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    bool Start() noexcept {
        return registered && world && world->Initialize().IsOk();
    }

    ObjectHandle Level() const noexcept {
        return world->PersistentLevel();
    }

    // label(비면 두지 않는다)을 가진 Actor를 Spawn하고 루트 SceneComponent를 둔다(root가 거짓이면
    // 루트 없음).
    template <class T = Actor>
    ObjectHandle Spawn(StringView label, bool root = true) noexcept {
        auto spawned = world->SpawnActor<T>();
        if (!spawned) {
            return {};
        }

        const ObjectHandle actor = spawned.Value();
        if (!label.IsEmpty()) {
            auto named = world->With<Actor>(
                actor, [&](Actor& value) noexcept { return value.SetLabel(label); });
            if (!named) {
                return {};
            }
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

    ObjectHandle RootOf(ObjectHandle actor) noexcept {
        auto root =
            world->With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
        return root ? root.Value() : ObjectHandle{};
    }

    // 레벨 폴더를 바로 넣고 그 안에 actors를 둔다(편집 명령 없이).
    bool Folder(const Guid& id, StringView label, const Guid& parent,
                Span<const ObjectHandle> actors = {}) noexcept {
        auto added = world->With<rocks::Level>(Level(), [&](rocks::Level& level) noexcept {
            return level.AddFolder(id, label, parent);
        });
        for (const ObjectHandle actor : actors) {
            auto set =
                world->With<Actor>(actor, [&](Actor& value) noexcept { value.SetFolderId(id); });
            if (!set) {
                return false;
            }
        }

        return added.IsOk();
    }

    // child 루트를 parent 루트에 붙인다.
    bool Attach(ObjectHandle child, ObjectHandle parent) noexcept {
        const ObjectHandle parentRoot = RootOf(parent);
        auto attached =
            world->With<SceneComponent>(RootOf(child), [&](SceneComponent& scene) noexcept {
                return scene.AttachTo(parentRoot);
            });
        return attached.IsOk();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken lampToken;
    TypeRegistrationToken partToken;
    TypeRegistrationToken generatedToken;
    bool hasLampToken = false;
    bool hasPartToken = false;
    bool hasGeneratedToken = false;
    bool registered = false;
    UniquePtr<World> world;
};

StringView LabelAt(const OutlinerModel& model, uint32 index) noexcept {
    return index == OutlinerNoItem ? StringView() : model.Item(index).label.View();
}

StringView RootLabel(const OutlinerModel& model, uint32 index) noexcept {
    return LabelAt(model, model.RootAt(index));
}

} // namespace

TEST(OutlinerModel_HierarchyFollowsRootAttachment) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle parent = fixture.Spawn("Parent");
    const ObjectHandle child = fixture.Spawn("Child");
    const ObjectHandle grandchild = fixture.Spawn("Grandchild");
    const ObjectHandle loose = fixture.Spawn("Loose", false);
    REQUIRE(!parent.IsNull() && !child.IsNull() && !grandchild.IsNull() && !loose.IsNull());
    REQUIRE(fixture.Attach(child, parent));
    REQUIRE(fixture.Attach(grandchild, child));

    OutlinerModel model(fixture.allocator);
    REQUIRE(model.Rebuild(*fixture.world, fixture.Level(), OutlinerTestLevelName).IsOk());
    CHECK(model.ItemCount() == 4u);
    // 0번 WorldSettings는 행이 없다(Docs/Design/WorldSettings 5.3절 — UE IsActorDisplayable).
    const ObjectHandle settings = fixture.world->LevelWorldSettings(fixture.Level());
    REQUIRE(!settings.IsNull());
    CHECK(model.FindByActor(settings) == OutlinerNoItem);
    // 뿌리는 부착 부모가 없는 둘이다(루트 없음도 뿌리 — Item Label 오름).
    REQUIRE(model.RootCount() == 2u);
    CHECK(RootLabel(model, 0) == "Loose");
    CHECK(RootLabel(model, 1) == "Parent");
    const uint32 parentItem = model.FindByActor(parent);
    const uint32 childItem = model.FindByActor(child);
    const uint32 grandchildItem = model.FindByActor(grandchild);
    REQUIRE(parentItem != OutlinerNoItem);
    REQUIRE(childItem != OutlinerNoItem);
    REQUIRE(grandchildItem != OutlinerNoItem);
    CHECK(model.RootAt(1) == parentItem);
    CHECK(model.Item(parentItem).parent == OutlinerNoItem);
    CHECK(model.Item(childItem).parent == parentItem);
    CHECK(model.Item(grandchildItem).parent == childItem);
    REQUIRE(model.ChildCount(parentItem) == 1u);
    CHECK(model.ChildAt(parentItem, 0) == childItem);
    REQUIRE(model.ChildCount(childItem) == 1u);
    CHECK(model.ChildAt(childItem, 0) == grandchildItem);
    CHECK(model.ChildCount(grandchildItem) == 0u);
    // 범위 밖은 표지다.
    CHECK(model.RootAt(2) == OutlinerNoItem);
    CHECK(model.ChildAt(parentItem, 1) == OutlinerNoItem);
    CHECK(model.ChildAt(OutlinerNoItem, 0) == OutlinerNoItem);
    CHECK(model.ChildCount(OutlinerNoItem) == 0u);
    CHECK(model.FindByActor(ObjectHandle{}) == OutlinerNoItem);
    CHECK(model.FindByKey(0) == OutlinerNoItem);
    // 다시 떼면 뿌리로 돌아온다.
    auto detached = fixture.world->With<SceneComponent>(
        fixture.RootOf(child), [](SceneComponent& scene) noexcept { return scene.Detach(); });
    REQUIRE(detached.IsOk());
    REQUIRE(model.Rebuild(*fixture.world, fixture.Level(), OutlinerTestLevelName).IsOk());
    CHECK(model.RootCount() == 3u);
    CHECK(model.Item(model.FindByActor(child)).parent == OutlinerNoItem);
}

// Actor가 정한 부모 아래에 보인다. 부착보다 먼저다. 그 부모가 없어지거나 고리가 되면 부착
// 부모다. 자식 고르기와 놓기의 판정도 같은 부모를 본다.
TEST(OutlinerModel_ActorChoosesParent) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle whole = fixture.Spawn("Whole");
    const ObjectHandle part = fixture.Spawn<OutlinerPartActor>("Part");
    const ObjectHandle other = fixture.Spawn("Other");
    REQUIRE(!whole.IsNull() && !part.IsNull() && !other.IsNull());
    OutlinerModel model(fixture.allocator);
    REQUIRE(model.Rebuild(world, fixture.Level(), OutlinerTestLevelName));
    CHECK(model.RootCount() == 3 && OutlinerActions::ParentActor(world, part).IsNull());

    const ObjectHandle dragged[] = {part};
    CHECK(OutlinerActions::CheckAttach(world, dragged, whole) == ActorAttachCheck::Allowed);
    REQUIRE(world.With<OutlinerPartActor>(
        part, [&](OutlinerPartActor& value) noexcept { value.whole = whole; }));
    REQUIRE(model.Rebuild(world, fixture.Level(), OutlinerTestLevelName));
    CHECK(model.RootCount() == 2);
    const uint32 wholeItem = model.FindByActor(whole);
    REQUIRE(model.ChildCount(wholeItem) == 1);
    CHECK(model.Item(model.ChildAt(wholeItem, 0)).actor == part);
    CHECK(OutlinerActions::CheckAttach(world, dragged, whole) == ActorAttachCheck::AlreadyAttached);
    CHECK(OutlinerActions::CheckAttach(world, dragged, other) == ActorAttachCheck::Allowed);
    CHECK(OutlinerActions::CheckDetach(world, dragged) == ActorAttachCheck::NotAttached);

    REQUIRE(fixture.Attach(part, other));
    CHECK(OutlinerActions::ParentActor(world, part) == whole);
    CHECK(OutlinerActions::CheckDetach(world, dragged) == ActorAttachCheck::Allowed);

    // whole을 part에 붙이면 둘이 서로의 부모다. part가 부착 부모로 돌아가 셋이 한 줄로 이어진다.
    REQUIRE(fixture.Attach(whole, part));
    REQUIRE(model.Rebuild(world, fixture.Level(), OutlinerTestLevelName));
    REQUIRE(model.RootCount() == 1);
    CHECK(model.Item(model.RootAt(0)).actor == other);
    const uint32 partItem = model.FindByActor(part);
    CHECK(model.Item(partItem).parent == model.RootAt(0));
    CHECK(model.Item(model.FindByActor(whole)).parent == partItem);

    REQUIRE(world.DestroyActor(whole));
    CHECK(OutlinerActions::ParentActor(world, part) == other);
    REQUIRE(world.Settle());
    CHECK(OutlinerActions::ParentActor(world, part) == other);
    REQUIRE(model.Rebuild(world, fixture.Level(), OutlinerTestLevelName));
    CHECK(model.Item(model.FindByActor(part)).parent == model.FindByActor(other));
}

// 보이지 않는 Actor(24.5절 세부 14)는 행도 부착 후보도 없고 Select All과 같은 클래스 고르기에도
// 들지 않는다.
TEST(OutlinerModel_HidesUnlistedActors) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle shown = fixture.Spawn("Shown");
    const ObjectHandle generated = fixture.Spawn<OutlinerGeneratedActor>("Generated");
    REQUIRE(!shown.IsNull() && !generated.IsNull());
    CHECK(OutlinerActions::IsHiddenActor(world, generated));
    CHECK(!OutlinerActions::IsHiddenActor(world, shown));
    CHECK(!OutlinerActions::IsLevelActor(world, fixture.Level(), generated));
    OutlinerModel model(fixture.allocator);
    REQUIRE(model.Rebuild(world, fixture.Level(), OutlinerTestLevelName));
    CHECK(model.RootCount() == 1 && model.FindByActor(generated) == OutlinerNoItem);
    Array<ObjectHandle> out(fixture.allocator);
    REQUIRE(LevelSelection::Collect(world, {}, LevelSelectionKind::All, {}, out));
    REQUIRE(out.Size() == 1);
    CHECK(out[0] == shown);

    // Actor 하나만 뺐다 다시 넣는다(Actor::SetListedInOutliner).
    const auto list = [&](bool listed) noexcept {
        return world.With<Actor>(
            shown, [listed](Actor& actor) noexcept { actor.SetListedInOutliner(listed); });
    };
    const uint64 revision = world.OutlinerListRevision();
    REQUIRE(list(false));
    CHECK(world.OutlinerListRevision() == revision + 1);
    REQUIRE(list(false) && model.Rebuild(world, fixture.Level(), OutlinerTestLevelName));
    CHECK(world.OutlinerListRevision() == revision + 1 && model.RootCount() == 0);
    REQUIRE(list(true) && model.Rebuild(world, fixture.Level(), OutlinerTestLevelName));
    CHECK(world.OutlinerListRevision() == revision + 2 && model.RootCount() == 1);
}

// 자식 고르기는 Actor가 정한 부모를 따른다. 그 부모가 다른 레벨이면 뿌리다.
TEST(OutlinerModel_ChosenParentSelectionAndLevels) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle whole = fixture.Spawn("Whole");
    const ObjectHandle part = fixture.Spawn<OutlinerPartActor>("Part");
    const ObjectHandle under = fixture.Spawn("Under");
    REQUIRE(!whole.IsNull() && !part.IsNull() && !under.IsNull());
    REQUIRE(fixture.Attach(under, part));
    const auto choose = [&](ObjectHandle parent) noexcept {
        return world
            .With<OutlinerPartActor>(
                part, [&](OutlinerPartActor& value) noexcept { value.whole = parent; })
            .IsOk();
    };
    REQUIRE(choose(whole));
    const ObjectHandle chosen[] = {whole};
    Array<ObjectHandle> out(fixture.allocator);
    REQUIRE(LevelSelection::Collect(world, {}, LevelSelectionKind::ImmediateChildren, chosen, out));
    REQUIRE(out.Size() == 2);
    CHECK(out[0] == whole && out[1] == part);
    REQUIRE(LevelSelection::Collect(world, {}, LevelSelectionKind::AllDescendants, chosen, out));
    REQUIRE(out.Size() == 3);
    CHECK(out[2] == under);

    auto sublevel = world.CreateLevel("ChosenParentLevel");
    REQUIRE(sublevel);
    SpawnParams params;
    params.level = sublevel.Value();
    auto elsewhere = world.SpawnActor<Actor>(params);
    REQUIRE(elsewhere && choose(elsewhere.Value()));
    OutlinerModel model(fixture.allocator);
    REQUIRE(model.Rebuild(world, fixture.Level(), OutlinerTestLevelName));
    const uint32 item = model.FindByActor(part);
    REQUIRE(item != OutlinerNoItem);
    CHECK(model.Item(item).parent == OutlinerNoItem);
    CHECK(model.FindByActor(elsewhere.Value()) == OutlinerNoItem);
}

TEST(OutlinerModel_SortsByLabelAndType) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(!fixture.Spawn("beta").IsNull());
    const ObjectHandle firstSame = fixture.Spawn("Same");
    const ObjectHandle lampActor = fixture.Spawn<OutlinerLampActor>("Alpha");
    REQUIRE(!lampActor.IsNull());
    const ObjectHandle secondSame = fixture.Spawn("same");
    REQUIRE(!fixture.Spawn("gamma").IsNull());
    REQUIRE(!firstSame.IsNull() && !secondSame.IsNull());

    OutlinerModel model(fixture.allocator);
    REQUIRE(model.Rebuild(*fixture.world, fixture.Level(), OutlinerTestLevelName).IsOk());
    REQUIRE(model.RootCount() == 5u);
    // 처음은 Item Label 오름(대소문자 무시)이고 같은 값은 Spawn 순이다.
    CHECK(model.SortColumn() == OutlinerSortColumn::Label);
    CHECK(model.IsAscending());
    CHECK(RootLabel(model, 0) == "Alpha");
    CHECK(RootLabel(model, 1) == "beta");
    CHECK(RootLabel(model, 2) == "gamma");
    CHECK(model.RootAt(3) == model.FindByActor(firstSame));
    CHECK(model.RootAt(4) == model.FindByActor(secondSame));

    // 내림은 값만 뒤집고 같은 값은 여전히 Spawn 순이다.
    REQUIRE(model.SetSort(OutlinerSortColumn::Label, false).IsOk());
    CHECK(!model.IsAscending());
    CHECK(model.RootAt(0) == model.FindByActor(firstSame));
    CHECK(model.RootAt(1) == model.FindByActor(secondSame));
    CHECK(RootLabel(model, 2) == "gamma");
    CHECK(RootLabel(model, 3) == "beta");
    CHECK(RootLabel(model, 4) == "Alpha");

    // Type 열: 타입 이름 다음 label이다. 기본 Actor 타입 이름과 견줘 기대 순서를 정한다.
    const uint32 lamp = model.FindByActor(lampActor);
    const StringView lampType = model.Item(lamp).type.View();
    const StringView actorType = model.Item(model.FindByActor(firstSame)).type.View();
    REQUIRE(!lampType.IsEmpty());
    REQUIRE(!actorType.IsEmpty());
    REQUIRE(CompareIgnoringAsciiCase(lampType, actorType) != 0);
    REQUIRE(model.SetSort(OutlinerSortColumn::Type, true).IsOk());
    CHECK(model.SortColumn() == OutlinerSortColumn::Type);
    const bool lampFirst = CompareIgnoringAsciiCase(lampType, actorType) < 0;
    CHECK(model.RootAt(lampFirst ? 0 : 4) == lamp);
    // 같은 타입 안은 label 오름이다.
    CHECK(RootLabel(model, lampFirst ? 1 : 0) == "beta");
    CHECK(RootLabel(model, lampFirst ? 2 : 1) == "gamma");
}

// 이름 속 숫자는 값이고 '_'는 건너뛴다(Docs/Design/Localization 5.11절 "이름 순서" — UE
// FNumericStringWrapper). 값이 같은 이름(Wall3·wall_3)은 짧은 것이 앞이다.
TEST(OutlinerModel_NumbersSortByValue) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const StringView spawned[] = {"Wall10_Left", "wall_3", "Wall2_Right", "Wall3", "Wall"};
    for (const StringView label : spawned) {
        REQUIRE(!fixture.Spawn(label).IsNull());
    }

    OutlinerModel model(fixture.allocator);
    REQUIRE(model.Rebuild(*fixture.world, fixture.Level(), OutlinerTestLevelName).IsOk());
    const StringView sorted[] = {"Wall", "Wall2_Right", "Wall3", "wall_3", "Wall10_Left"};
    constexpr uint32 count = 5;
    REQUIRE(model.RootCount() == count);
    for (uint32 index = 0; index < count; ++index) {
        CHECK(RootLabel(model, index) == sorted[index]);
    }

    REQUIRE(model.SetSort(OutlinerSortColumn::Label, false).IsOk());
    for (uint32 index = 0; index < count; ++index) {
        CHECK(RootLabel(model, index) == sorted[count - 1 - index]);
    }
}

// 보이기 눈(Docs/Design/RocksStrata 44.4.2절 4): 숨김을 다시 읽고, 보임 정렬은 숨긴 것 먼저이며
// 같은 값은 방향과 무관하게 이름 오름이다. World 줄은 뿌리 하나라도 보이면 보임이고, 자손 모으기는
// 거르기에 든 것만 낸다.
TEST(OutlinerModel_VisibilitySortsAndCollects) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle room = fixture.Spawn("Room");
    const ObjectHandle lamp = fixture.Spawn("Lamp");
    const ObjectHandle bulb = fixture.Spawn("Bulb");
    const ObjectHandle floor = fixture.Spawn("Floor");
    REQUIRE(!room.IsNull() && !lamp.IsNull() && !bulb.IsNull() && !floor.IsNull());
    REQUIRE(fixture.Attach(lamp, room));
    REQUIRE(fixture.Attach(bulb, lamp));
    const auto hide = [&](ObjectHandle actor, bool hidden) noexcept {
        return fixture.world
            ->With<Actor>(
                actor,
                [hidden](Actor& value) noexcept { value.SetTemporarilyHiddenInEditor(hidden); })
            .IsOk();
    };

    OutlinerModel model(fixture.allocator);
    // 빈 모델은 숨긴 것이 없다.
    CHECK(model.IsWorldVisible());
    REQUIRE(hide(floor, true));
    REQUIRE(model.Rebuild(*fixture.world, fixture.Level(), OutlinerTestLevelName).IsOk());
    CHECK(model.Item(model.FindByActor(floor)).hidden);
    CHECK(!model.Item(model.FindByActor(room)).hidden);
    CHECK(model.IsWorldVisible());
    CHECK(!model.RefreshVisibility(*fixture.world));

    REQUIRE(model.SetSort(OutlinerSortColumn::Visibility, true).IsOk());
    CHECK(RootLabel(model, 0) == "Floor");
    CHECK(RootLabel(model, 1) == "Room");
    REQUIRE(model.SetSort(OutlinerSortColumn::Visibility, false).IsOk());
    CHECK(RootLabel(model, 0) == "Room");
    REQUIRE(hide(room, true));
    CHECK(model.RefreshVisibility(*fixture.world));
    CHECK(!model.IsWorldVisible());
    REQUIRE(model.SetSort(OutlinerSortColumn::Visibility, false).IsOk());
    CHECK(RootLabel(model, 0) == "Floor");
    CHECK(RootLabel(model, 1) == "Room");

    Array<ObjectHandle> actors(fixture.allocator);
    REQUIRE(model.AppendSubtree(model.FindByActor(room), actors).IsOk());
    REQUIRE(actors.Size() == 3u);
    CHECK(actors[0] == room);
    CHECK(actors[1] == lamp);
    CHECK(actors[2] == bulb);
    CHECK(model.AppendSubtree(OutlinerNoItem, actors).IsOk());
    CHECK(actors.Size() == 3u);

    REQUIRE(model.SetFilter("lamp").IsOk());
    actors.Clear();
    REQUIRE(model.AppendSubtree(model.FindByActor(room), actors).IsOk());
    CHECK(actors.Size() == 2u);
}

TEST(OutlinerModel_FilterKeepsAncestors) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle parent = fixture.Spawn("Room");
    const ObjectHandle child = fixture.Spawn("Lamp");
    const ObjectHandle other = fixture.Spawn("Floor");
    REQUIRE(!parent.IsNull() && !child.IsNull() && !other.IsNull());
    REQUIRE(fixture.Attach(child, parent));

    OutlinerModel model(fixture.allocator);
    REQUIRE(model.Rebuild(*fixture.world, fixture.Level(), OutlinerTestLevelName).IsOk());
    CHECK(!model.IsFiltering());
    CHECK(model.CountActors().total == 3u);
    CHECK(model.CountActors().shown == 3u);

    // 대소문자 무시 부분 일치 — 맞는 Lamp와 그 조상 Room이 든다.
    REQUIRE(model.SetFilter("AMP").IsOk());
    CHECK(model.IsFiltering());
    CHECK(model.Filter() == "AMP");
    REQUIRE(model.RootCount() == 1u);
    const uint32 room = model.FindByActor(parent);
    CHECK(model.RootAt(0) == room);
    REQUIRE(model.ChildCount(room) == 1u);
    CHECK(model.ChildAt(room, 0) == model.FindByActor(child));
    CHECK(!model.Item(model.FindByActor(other)).included);
    CHECK(model.CountActors().total == 3u);
    CHECK(model.CountActors().shown == 2u);

    // 조상만 맞으면 자식은 들지 않는다.
    REQUIRE(model.SetFilter("room").IsOk());
    CHECK(model.RootCount() == 1u);
    CHECK(model.ChildCount(room) == 0u);
    CHECK(model.CountActors().shown == 1u);

    // 맞는 것이 없으면 비고, 다시 만들어도 거르기는 남는다.
    REQUIRE(model.SetFilter("nothing").IsOk());
    CHECK(model.RootCount() == 0u);
    CHECK(model.CountActors().shown == 0u);
    REQUIRE(model.SetFilter("lamp").IsOk());
    REQUIRE(model.Rebuild(*fixture.world, fixture.Level(), OutlinerTestLevelName).IsOk());
    CHECK(model.IsFiltering());
    CHECK(model.CountActors().shown == 2u);

    // 빈 query는 모두 보인다.
    REQUIRE(model.SetFilter("").IsOk());
    CHECK(!model.IsFiltering());
    CHECK(model.RootCount() == 2u);
    CHECK(model.CountActors().shown == 3u);
}

TEST(OutlinerModel_KeysStayStableAcrossRebuilds) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.Spawn("First");
    const ObjectHandle second = fixture.Spawn("Second");
    const ObjectHandle third = fixture.Spawn("Third");
    REQUIRE(!first.IsNull() && !second.IsNull() && !third.IsNull());

    OutlinerModel model(fixture.allocator);
    REQUIRE(model.Rebuild(*fixture.world, fixture.Level(), OutlinerTestLevelName).IsOk());
    const uint64 firstKey = model.Item(model.FindByActor(first)).key;
    const uint64 secondKey = model.Item(model.FindByActor(second)).key;
    const uint64 thirdKey = model.Item(model.FindByActor(third)).key;
    CHECK(firstKey != 0);
    CHECK(secondKey != 0);
    CHECK(thirdKey != 0);
    CHECK(firstKey != secondKey);
    CHECK(secondKey != thirdKey);
    CHECK(firstKey != thirdKey);
    CHECK(model.FindByKey(secondKey) == model.FindByActor(second));

    // 이름을 바꾸고 하나를 지워도 남은 Actor의 키는 같다(펼침·선택이 이어진다).
    auto renamed = fixture.world->With<Actor>(
        first, [](Actor& value) noexcept { return value.SetLabel("Renamed"); });
    REQUIRE(renamed.IsOk());
    REQUIRE(fixture.world->DestroyActor(second).IsOk());
    REQUIRE(model.Rebuild(*fixture.world, fixture.Level(), OutlinerTestLevelName).IsOk());
    CHECK(model.ItemCount() == 2u);
    CHECK(model.FindByActor(second) == OutlinerNoItem);
    CHECK(model.FindByKey(secondKey) == OutlinerNoItem);
    REQUIRE(model.FindByKey(firstKey) != OutlinerNoItem);
    CHECK(model.Item(model.FindByKey(firstKey)).actor == first);
    CHECK(model.Item(model.FindByKey(firstKey)).label.View() == "Renamed");
    REQUIRE(model.FindByKey(thirdKey) != OutlinerNoItem);
    CHECK(model.Item(model.FindByKey(thirdKey)).actor == third);
}

TEST(OutlinerModel_EmptyLabelShowsTypeName) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle unnamed = fixture.Spawn("");
    const ObjectHandle named = fixture.Spawn("Named");
    REQUIRE(!unnamed.IsNull() && !named.IsNull());

    OutlinerModel model(fixture.allocator);
    REQUIRE(model.Rebuild(*fixture.world, fixture.Level(), OutlinerTestLevelName).IsOk());
    const OutlinerItem& empty = model.Item(model.FindByActor(unnamed));
    CHECK(empty.labelEmpty);
    CHECK(!empty.type.IsEmpty());
    CHECK(empty.label.View() == empty.type.View());
    const OutlinerItem& plain = model.Item(model.FindByActor(named));
    CHECK(!plain.labelEmpty);
    CHECK(plain.label.View() == "Named");
    // 보일 이름으로 거른다(UE도 표시 이름으로 거른다).
    REQUIRE(model.SetFilter(empty.type.View()).IsOk());
    CHECK(model.Item(model.FindByActor(unnamed)).included);
}

TEST(OutlinerModel_OtherLevelListsNothing) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(!fixture.Spawn("Actor").IsNull());

    OutlinerModel model(fixture.allocator);
    REQUIRE(model.Rebuild(*fixture.world, fixture.Level(), OutlinerTestLevelName).IsOk());
    CHECK(model.ItemCount() == 1u);
    // 레벨이 다르면(여기서는 null) 아무것도 들지 않는다.
    REQUIRE(model.Rebuild(*fixture.world, ObjectHandle{}, OutlinerTestLevelName).IsOk());
    CHECK(model.ItemCount() == 0u);
    CHECK(model.RootCount() == 0u);
    CHECK(model.CountActors().total == 0u);
    model.Clear();
    CHECK(model.ItemCount() == 0u);
}

// 도는 게임의 World는 모든 Level의 Actor를 담고, 편집 World에 짝이 없는 것을 표시한다(54.4절).
TEST(OutlinerModel_GameWorldListsEveryLevel) {
    Fixture edit;
    Fixture game(WorldKind::Tryout);
    REQUIRE(edit.Start() && game.Start());
    const ObjectHandle original = edit.Spawn("Lamp");
    REQUIRE(!original.IsNull());
    const auto entity = edit.world->With<Actor>(
        original, [](Actor& value) noexcept { return value.GetEntityGuid(); });
    REQUIRE(entity);

    auto map = game.world->CreateLevel("Map");
    REQUIRE(map);
    SpawnParams params;
    params.level = map.Value();
    params.entityGuid = entity.Value();
    const auto placed = game.world->SpawnActor<Actor>(params);
    REQUIRE(placed);
    const ObjectHandle spawned = game.Spawn("Bullet");
    REQUIRE(!spawned.IsNull());

    OutlinerModel model(game.allocator);
    REQUIRE(model.Rebuild(*game.world, map.Value(), OutlinerTestLevelName, edit.world.Get()));
    REQUIRE(model.ItemCount() == 2u);
    CHECK(!model.Item(model.FindByActor(placed.Value())).gameOnly);
    CHECK(model.Item(model.FindByActor(spawned)).gameOnly);

    // 비교할 편집 World가 없으면 표시하지 않는다.
    REQUIRE(model.Rebuild(*game.world, map.Value(), OutlinerTestLevelName));
    CHECK(!model.Item(model.FindByActor(spawned)).gameOnly);

    // 짝은 두 World에서 같은 키다(펼침이 이어진다).
    REQUIRE(model.Rebuild(*game.world, map.Value(), OutlinerTestLevelName, edit.world.Get()));
    const uint64 key = model.Item(model.FindByActor(placed.Value())).key;
    OutlinerModel editModel(edit.allocator);
    REQUIRE(editModel.Rebuild(*edit.world, edit.Level(), OutlinerTestLevelName));
    CHECK(editModel.FindByKey(key) == editModel.FindByActor(original));
}

// Actor 폴더(46.5절 — UE FActorFolderTreeItem): 폴더는 정렬 방향과 무관하게 먼저이고, 부착 부모가
// 폴더보다 앞서며, 없는 폴더의 Actor는 뿌리다. 수는 Actor만 세고 키는 다시 만들어도 같다.
TEST(OutlinerModel_FoldersComeFirst) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle apple = fixture.Spawn("Apple");
    const ObjectHandle inside = fixture.Spawn("Inside");
    const ObjectHandle child = fixture.Spawn("Child");
    const ObjectHandle lost = fixture.Spawn("Lost");
    REQUIRE(!apple.IsNull() && !inside.IsNull() && !child.IsNull() && !lost.IsNull());
    REQUIRE(fixture.Attach(child, inside));
    constexpr Guid Props{1, 1};
    constexpr Guid Zoo{1, 2};
    constexpr Guid Small{1, 3};
    constexpr Guid Missing{1, 9};
    // 부착된 child에도 폴더를 적는다 — 부모 밑에 남는다.
    const ObjectHandle inProps[] = {inside, child};
    REQUIRE(fixture.Folder(Zoo, "Zoo", Guid{}));
    REQUIRE(fixture.Folder(Props, "Props", Guid{}, inProps));
    REQUIRE(fixture.Folder(Small, "Small", Props));
    REQUIRE(fixture.world->With<Actor>(lost,
                                       [&](Actor& value) noexcept { value.SetFolderId(Missing); }));

    OutlinerModel model(fixture.allocator);
    REQUIRE(model.Rebuild(*fixture.world, fixture.Level(), OutlinerTestLevelName).IsOk());
    REQUIRE(model.RootCount() == 4u);
    CHECK(RootLabel(model, 0) == "Props");
    CHECK(RootLabel(model, 1) == "Zoo");
    CHECK(RootLabel(model, 2) == "Apple");
    CHECK(RootLabel(model, 3) == "Lost");
    const uint32 props = model.FindByFolder(Props);
    REQUIRE(model.IsFolder(props));
    CHECK(!model.IsActor(props));
    CHECK(model.IsActor(model.FindByActor(apple)));
    CHECK(!model.IsFolder(OutlinerNoItem));
    CHECK(model.FindByFolder(Missing) == OutlinerNoItem);
    CHECK(model.FindByFolder(Guid{}) == OutlinerNoItem);
    REQUIRE(model.ChildCount(props) == 2u);
    CHECK(model.ChildAt(props, 0) == model.FindByFolder(Small));
    CHECK(model.ChildAt(props, 1) == model.FindByActor(inside));
    CHECK(model.Item(model.FindByActor(child)).parent == model.FindByActor(inside));
    CHECK(model.CountActors().total == 4u);
    CHECK(model.CountActors().shown == 4u);

    // 내림이면 폴더끼리·Actor끼리만 뒤집힌다.
    REQUIRE(model.SetSort(OutlinerSortColumn::Label, false).IsOk());
    CHECK(RootLabel(model, 0) == "Zoo");
    CHECK(RootLabel(model, 1) == "Props");
    CHECK(RootLabel(model, 2) == "Lost");
    CHECK(RootLabel(model, 3) == "Apple");

    // 폴더 이름을 바꾸고 하나를 지워도 키가 같다(펼침이 이어진다).
    const uint64 propsKey = model.Item(props).key;
    const uint64 insideKey = model.Item(model.FindByActor(inside)).key;
    CHECK(propsKey != 0u);
    REQUIRE(fixture.world->With<Level>(fixture.Level(), [&](Level& level) noexcept {
        if (auto renamed = level.SetFolderLabel(Props, "Renamed"); !renamed) {
            return renamed;
        }

        return level.RemoveFolder(Zoo);
    }));
    REQUIRE(model.Rebuild(*fixture.world, fixture.Level(), OutlinerTestLevelName).IsOk());
    REQUIRE(model.FindByKey(propsKey) == model.FindByFolder(Props));
    CHECK(model.Item(model.FindByKey(propsKey)).label.View() == "Renamed");
    CHECK(model.FindByKey(insideKey) == model.FindByActor(inside));
    CHECK(model.FindByFolder(Zoo) == OutlinerNoItem);

    // 레벨이 없으면 폴더도 없다.
    REQUIRE(model.Rebuild(*fixture.world, ObjectHandle{}, OutlinerTestLevelName).IsOk());
    CHECK(model.ItemCount() == 0u);
    CHECK(model.Folders().Folders().IsEmpty());
}

// 폴더 거르기·눈·안의 것(46.5절): 맞는 Actor의 폴더 조상이 들고, 이름이 맞는 폴더는 안의 것을
// 끌고 오지 않는다. 폴더의 눈은 안의 보이는 Actor가 하나라도 있으면 켜지고 빈 폴더는 눈이 없다.
TEST(OutlinerModel_FolderFilterEyeAndContents) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle lamp = fixture.Spawn("Lamp");
    const ObjectHandle bulb = fixture.Spawn("Bulb");
    const ObjectHandle chair = fixture.Spawn("Chair");
    REQUIRE(!lamp.IsNull() && !bulb.IsNull() && !chair.IsNull());
    REQUIRE(fixture.Attach(bulb, lamp));
    constexpr Guid Room{2, 1};
    constexpr Guid Lights{2, 2};
    constexpr Guid Empty{2, 3};
    const ObjectHandle inRoom[] = {chair};
    const ObjectHandle inLights[] = {lamp, bulb};
    REQUIRE(fixture.Folder(Room, "Room", Guid{}, inRoom));
    REQUIRE(fixture.Folder(Lights, "Lights", Room, inLights));
    REQUIRE(fixture.Folder(Empty, "Empty", Guid{}));

    OutlinerModel model(fixture.allocator);
    REQUIRE(model.Rebuild(*fixture.world, fixture.Level(), OutlinerTestLevelName).IsOk());
    const uint32 room = model.FindByFolder(Room);
    const uint32 lights = model.FindByFolder(Lights);
    const uint32 empty = model.FindByFolder(Empty);
    CHECK(model.Item(room).containsActors);
    CHECK(model.Item(lights).containsActors);
    CHECK(!model.Item(empty).containsActors);
    CHECK(!model.Item(empty).hidden);

    // 안의 것: 바로 아래는 chair 하나, 자손은 셋이다. 폴더가 아니면 더하지 않는다.
    Array<ObjectHandle> actors(fixture.allocator);
    REQUIRE(model.AppendFolderActors(room, false, actors).IsOk());
    REQUIRE(actors.Size() == 1u);
    CHECK(actors[0] == chair);
    actors.Clear();
    REQUIRE(model.AppendFolderActors(room, true, actors).IsOk());
    CHECK(actors.Size() == 3u);
    actors.Clear();
    REQUIRE(model.AppendFolderActors(model.FindByActor(lamp), true, actors).IsOk());
    CHECK(actors.IsEmpty());

    // 눈: 안의 것을 모두 숨기면 꺼지고 빈 폴더는 그대로다.
    const auto hide = [&](ObjectHandle actor) noexcept {
        return fixture.world
            ->With<Actor>(actor,
                          [](Actor& value) noexcept { value.SetTemporarilyHiddenInEditor(true); })
            .IsOk();
    };
    REQUIRE(hide(lamp) && hide(bulb));
    CHECK(model.RefreshVisibility(*fixture.world));
    CHECK(model.Item(lights).hidden);
    CHECK(!model.Item(room).hidden);
    CHECK(model.IsWorldVisible());
    REQUIRE(hide(chair));
    CHECK(model.RefreshVisibility(*fixture.world));
    CHECK(model.Item(room).hidden);
    CHECK(!model.Item(empty).hidden);
    CHECK(!model.IsWorldVisible());

    // 거르기: Actor가 맞으면 폴더 조상까지, 폴더가 맞으면 폴더만 든다.
    REQUIRE(model.SetFilter("bulb").IsOk());
    REQUIRE(model.RootCount() == 1u);
    CHECK(model.RootAt(0) == room);
    REQUIRE(model.ChildCount(room) == 1u);
    CHECK(model.ChildAt(room, 0) == lights);
    CHECK(model.CountActors().total == 3u);
    CHECK(model.CountActors().shown == 2u);
    REQUIRE(model.SetFilter("room").IsOk());
    CHECK(model.RootCount() == 1u);
    CHECK(model.ChildCount(room) == 0u);
    CHECK(model.CountActors().shown == 0u);
}

// 빈 폴더 감추기(46.6절): Actor가 하나도 없는 폴더(하위까지)가 빠지고, 방금 만든 폴더는 조상과 함께
// 남으며, 설정을 바꾸면 그 예외를 잊는다. 검색과도 함께 듣는다.
TEST(OutlinerModel_HidesEmptyFolders) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle chair = fixture.Spawn("Chair");
    REQUIRE(!chair.IsNull());
    constexpr Guid House{3, 1};
    constexpr Guid Room{3, 2};
    constexpr Guid Attic{3, 3};
    constexpr Guid Box{3, 4};
    const ObjectHandle inRoom[] = {chair};
    REQUIRE(fixture.Folder(House, "House", Guid{}));
    REQUIRE(fixture.Folder(Room, "Room", House, inRoom));
    REQUIRE(fixture.Folder(Attic, "Attic", Guid{}));
    REQUIRE(fixture.Folder(Box, "Attic Box", Attic));

    OutlinerModel model(fixture.allocator);
    REQUIRE(model.Rebuild(*fixture.world, fixture.Level(), OutlinerTestLevelName).IsOk());
    const auto shown = [&](const Guid& folder) noexcept {
        return model.Item(model.FindByFolder(folder)).included;
    };
    CHECK(model.RootCount() == 2u);
    CHECK(shown(House) && shown(Room) && shown(Attic) && shown(Box));

    REQUIRE(model.SetHideEmptyFolders(true).IsOk());
    CHECK(model.RootCount() == 1u);
    CHECK(shown(House) && shown(Room) && !shown(Attic) && !shown(Box));
    CHECK(model.CountActors().shown == 1u);

    // 검색이 맞아도 빈 폴더는 나오지 않는다.
    REQUIRE(model.SetFilter("attic").IsOk());
    CHECK(model.RootCount() == 0u);
    REQUIRE(model.SetFilter({}).IsOk());

    // 방금 만든 폴더는 비어 있어도 조상과 함께 보인다. 다시 만들어도 그대로다.
    const Guid kept[] = {Box};
    REQUIRE(model.KeepFolders(kept).IsOk());
    REQUIRE(model.Rebuild(*fixture.world, fixture.Level(), OutlinerTestLevelName).IsOk());
    CHECK(model.RootCount() == 2u);
    CHECK(shown(Attic) && shown(Box));

    // 앞에 정한 것은 잊고, 여럿을 정할 수 있다.
    const Guid outer[] = {Attic};
    REQUIRE(model.KeepFolders(outer).IsOk());
    REQUIRE(model.Rebuild(*fixture.world, fixture.Level(), OutlinerTestLevelName).IsOk());
    CHECK(shown(Attic) && !shown(Box));
    const Guid several[] = {House, Box};
    REQUIRE(model.KeepFolders(several).IsOk());
    REQUIRE(model.Rebuild(*fixture.world, fixture.Level(), OutlinerTestLevelName).IsOk());
    CHECK(shown(House) && shown(Attic) && shown(Box));

    REQUIRE(model.SetHideEmptyFolders(true).IsOk());
    CHECK(!shown(Attic) && !shown(Box));
    REQUIRE(model.SetHideEmptyFolders(false).IsOk());
    CHECK(model.RootCount() == 2u);
    CHECK(shown(Attic) && shown(Box));
}

// 레벨 스크립트: 있을 때만 하나이고 어느 정렬에서나 폴더와 Actor보다 앞이다. Actor로 세지 않고 눈·
// 폴더·자손 계산에 들지 않으며, 이름으로 거른다. 붙은 Actor는 뿌리로 보인다.
TEST(OutlinerModel_LevelScriptItem) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.Spawn("Aardvark");
    const ObjectHandle second = fixture.Spawn("Zebra");
    REQUIRE(!first.IsNull() && !second.IsNull());
    REQUIRE(fixture.Folder(Guid{1, 1}, "AFolder", Guid{}));
    OutlinerModel model(fixture.allocator);
    const auto rebuild = [&]() noexcept {
        return model.Rebuild(*fixture.world, fixture.Level(), OutlinerTestLevelName).IsOk();
    };
    REQUIRE(rebuild());
    const uint32 without = model.ItemCount();
    CHECK(model.FindLevelScript() == OutlinerNoItem);
    CHECK(!model.IsLevelScript(model.RootAt(0)) && !model.IsLevelScript(OutlinerNoItem));

    auto made =
        fixture.world->SetLevelScript(fixture.Level(), ClassRef<LevelScript>::Of<LevelScript>());
    REQUIRE(made);
    const ObjectHandle script = made.Value();
    REQUIRE(rebuild());
    const uint32 item = model.FindByActor(script);
    REQUIRE(item != OutlinerNoItem);
    CHECK(model.ItemCount() == without + 1 && model.FindLevelScript() == item);
    CHECK(model.IsLevelScript(item) && !model.IsActor(item) && !model.IsFolder(item));
    CHECK(model.Item(item).label.View() == "Level Script" &&
          model.Item(item).type.View() == "LevelScript" && !model.Item(item).labelEmpty);
    CHECK(model.Item(item).parent == OutlinerNoItem &&
          model.FindByKey(model.Item(item).key) == item);

    const OutlinerSortColumn columns[] = {OutlinerSortColumn::Label, OutlinerSortColumn::Type,
                                          OutlinerSortColumn::Visibility};
    const bool directions[] = {true, false};
    for (const OutlinerSortColumn column : columns) {
        for (const bool ascending : directions) {
            REQUIRE(model.SetSort(column, ascending));
            CHECK(model.RootCount() == 4u && model.RootAt(0) == item);
            CHECK(model.IsFolder(model.RootAt(1)));
        }
    }

    REQUIRE(model.SetSort(OutlinerSortColumn::Label, true));
    CHECK(model.CountActors().total == 2u && model.CountActors().shown == 2u);

    // 보임: Actor를 모두 숨기면 World 줄도 숨김이다(레벨 스크립트는 세지 않는다).
    const ObjectHandle spawned[] = {first, second};
    for (const ObjectHandle actor : spawned) {
        REQUIRE(fixture.world->With<Actor>(
            actor, [](Actor& value) noexcept { value.SetTemporarilyHiddenInEditor(true); }));
    }

    CHECK(model.RefreshVisibility(*fixture.world) && !model.IsWorldVisible());
    CHECK(!model.Item(item).hidden);
    Array<ObjectHandle> actors(fixture.allocator);
    REQUIRE(model.AppendSubtree(item, actors));
    CHECK(actors.IsEmpty());

    REQUIRE(model.SetFilter("level scr"));
    CHECK(model.RootCount() == 1u && model.RootAt(0) == item && model.CountActors().shown == 0u);
    REQUIRE(model.SetFilter("zebra"));
    CHECK(model.RootCount() == 1u && model.RootAt(0) == model.FindByActor(second));
    REQUIRE(model.SetFilter({}));

    // Component를 더해 루트가 생긴 레벨 스크립트에 붙여도 그 줄은 자식을 갖지 않는다.
    auto root = fixture.world->AddComponent<SceneComponent>(script);
    REQUIRE(root);
    REQUIRE(fixture.world->With<Actor>(
        script, [&](Actor& value) noexcept { return value.SetRootComponent(root.Value()); }));
    REQUIRE(fixture.Attach(first, script));
    REQUIRE(rebuild());
    CHECK(model.ChildCount(model.FindByActor(script)) == 0u &&
          model.Item(model.FindByActor(first)).parent == OutlinerNoItem);

    // 다른 레벨의 목록에는 없고, 지우면 사라진다.
    auto sub = fixture.world->CreateLevel("OutlinerSubLevel");
    REQUIRE(sub);
    REQUIRE(model.Rebuild(*fixture.world, sub.Value(), OutlinerTestLevelName));
    CHECK(model.ItemCount() == 0u);
    REQUIRE(fixture.world->SetLevelScript(fixture.Level(), ClassRef<LevelScript>()));
    REQUIRE(rebuild());
    CHECK(model.ItemCount() == without && model.FindByActor(script) == OutlinerNoItem);
}

// World 줄(41장 41.4절 1 — UE FWorldTreeItem): Rebuild가 표지와 이름을 세우고, Actor 키는 World
// 키와 겹치지 않으며 FindByKey가 World 키를 찾지 않는다. 거르기는 Actor 뿌리만 줄이고 표지는
// 남는다. 항목은 타입을 쥔다(행 클래스 아이콘). Clear면 표지가 없다.
TEST(OutlinerModel_WorldItem) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle lamp = fixture.Spawn<OutlinerLampActor>("Lamp");
    const ObjectHandle plain = fixture.Spawn("Plain");
    REQUIRE(!lamp.IsNull() && !plain.IsNull());

    OutlinerModel model(fixture.allocator);
    CHECK(!model.HasWorldItem());
    CHECK(model.WorldLabel().IsEmpty());
    REQUIRE(model.Rebuild(*fixture.world, fixture.Level(), OutlinerTestLevelName).IsOk());
    CHECK(model.HasWorldItem());
    CHECK(model.WorldLabel() == OutlinerTestLevelName);
    CHECK(model.FindByKey(editor::OutlinerWorldItemKey) == OutlinerNoItem);
    for (uint32 i = 0; i < model.ItemCount(); ++i) {
        CHECK(model.Item(i).key != editor::OutlinerWorldItemKey);
        CHECK(model.Item(i).key != 0u);
    }

    const uint32 lampIndex = model.FindByActor(lamp);
    const uint32 plainIndex = model.FindByActor(plain);
    REQUIRE(lampIndex != OutlinerNoItem);
    REQUIRE(plainIndex != OutlinerNoItem);
    CHECK(model.Item(lampIndex).typeId == ObjectTypeIdOf<OutlinerLampActor>());
    CHECK(model.Item(plainIndex).typeId == ObjectTypeIdOf<Actor>());
    CHECK(model.RootCount() == 2u);

    // 맞는 것이 없는 검색: Actor 뿌리는 비지만 World 표지는 남는다(UE 검색 중에도 World 줄).
    REQUIRE(model.SetFilter("NoSuchActor").IsOk());
    CHECK(model.RootCount() == 0u);
    CHECK(model.HasWorldItem());
    CHECK(model.CountActors().shown == 0u);
    CHECK(model.CountActors().total == 2u);
    REQUIRE(model.SetFilter("").IsOk());
    CHECK(model.RootCount() == 2u);

    // 다시 만들면 새 이름이고, Clear면 표지·이름이 없다.
    REQUIRE(model.Rebuild(*fixture.world, fixture.Level(), "Other").IsOk());
    CHECK(model.WorldLabel() == StringView("Other"));
    // 레벨이 없으면(null) World 표지도 없다.
    REQUIRE(model.Rebuild(*fixture.world, ObjectHandle{}, OutlinerTestLevelName).IsOk());
    CHECK(!model.HasWorldItem());
    CHECK(model.WorldLabel().IsEmpty());
    REQUIRE(model.Rebuild(*fixture.world, fixture.Level(), OutlinerTestLevelName).IsOk());
    CHECK(model.HasWorldItem());
    model.Clear();
    CHECK(!model.HasWorldItem());
    CHECK(model.WorldLabel().IsEmpty());
}

} // namespace outliner_model_tests_file

#endif
