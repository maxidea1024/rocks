#include "../Private/LevelScript/LevelScriptUses.h"
#include "LevelScriptStageTestSupport.h"

#include <Base/Compiler.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/WorldEditing/EntityReferenceRead.h>
#include <Object/PropertyPath.h>
#include <ReflectionTestFixtures/InstancedStructFixture.generated.h>
#include <TestSupport/Test.h>
#include <World/Component.generated.h>
#include <WorldTestFixtures/CommandShapeFixture.generated.h>
#include <WorldTestFixtures/EntityReferenceFixture.generated.h>
#include <WorldTestFixtures/ExpandedReferenceFixture.generated.h>

// 레벨 스크립트가 Actor를 가리키는 자리를 찾는 시험이다(Docs/Design/LevelScript 11.10절 "지우기
// 경고"): 객체 참조와 저장되는 참조, 배열·Map·struct 안의 값, 아래 객체, Actor의 컴포넌트를
// 가리키는 값, 없어진 컴포넌트를 가리키는 값, 저장되지 않는 객체, 읽지 못한 값, 다른 Actor와 빈 값.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace level_script_uses_tests_file {

using namespace level_script_test;
using editor::FindLevelScriptUses;
using editor::LevelScriptUse;
using world_fixture::CommandShapeProbeComponent;
using world_fixture::EntityReferenceProbeComponent;
using world_fixture::ExpandedReferenceProbe;

namespace {

struct UsesBench {
    explicit UsesBench(AssetEnv& env) noexcept : stage(env), uses(env.allocator) {
    }

    World& Edited() noexcept {
        return stage.bench.Edited();
    }

    // actor를 가리키는 자리의 수다.
    usize Find(ObjectHandle actor) noexcept {
        const ObjectHandle actors[] = {actor};
        CHECK(FindLevelScriptUses(Edited(), stage.bench.scene.levels->Level(), actors, uses,
                                  isComplete));
        return uses.Size();
    }

    template <typename C>
    ObjectHandle AddPart() noexcept {
        auto added = Edited().AddComponent<C>(stage.bench.Script());
        CHECK(added);
        return added ? added.Value() : ObjectHandle{};
    }

    void Set(ObjectHandle holder, StringView text, ObjectHandle value) noexcept {
        PropertyPathBuffer path;
        CHECK(ParsePropertyPath(Edited().Objects(), Edited().Access(), holder, text, path));
        const ObjectHandle holders[] = {holder};
        CHECK(stage.bench.scene.levels->Commands()
                  .SetEntityReference(stage.bench.scene.Header(), holders, path.View(), value)
                  .IsSuccess());
    }

    // uses[index]의 경로가 text 경로와 같은 값을 가리키는지다.
    bool IsAt(usize index, ObjectHandle holder, StringView text) noexcept {
        if (index >= uses.Size() || uses[index].object != holder) {
            return false;
        }

        String found(stage.allocator);
        String wanted(stage.allocator);
        PropertyPathBuffer path;
        return ParsePropertyPath(Edited().Objects(), Edited().Access(), holder, text, path) &&
               FormatPropertyPath(Edited().Objects(), Edited().Access(), holder, uses[index].Path(),
                                  found) &&
               FormatPropertyPath(Edited().Objects(), Edited().Access(), holder, path.View(),
                                  wanted) &&
               found.View() == wanted.View();
    }

    StageBench stage;
    Array<LevelScriptUse> uses;
    bool isComplete = false;
};

} // namespace

TEST(LevelScriptUses_FindsAnObjectReference) {
    AssetEnv env;
    REQUIRE(env.Ready());
    UsesBench bench(env);
    CHECK(bench.Find(bench.stage.gate) == 0);

    bench.stage.Point(bench.stage.gate);
    REQUIRE(bench.Find(bench.stage.gate) == 1);
    CHECK(bench.uses[0].object == bench.stage.bench.Script());
    CHECK(bench.uses[0].actor == bench.stage.gate);
    CHECK(bench.uses[0].field.View() == "Gate");
    CHECK(!bench.uses[0].isSaved);
    CHECK(bench.isComplete);

    // 다른 Actor와 빈 목록에는 없다.
    CHECK(bench.Find(bench.stage.Spawn("Other")) == 0);
    CHECK(FindLevelScriptUses(bench.Edited(), bench.stage.bench.scene.levels->Level(), {},
                              bench.uses, bench.isComplete));
    CHECK(bench.uses.IsEmpty());
}

TEST(LevelScriptUses_FindsReferencesInContainers) {
    AssetEnv env;
    REQUIRE(env.Ready());
    UsesBench bench(env);
    const ObjectHandle gate = bench.stage.gate;
    const ObjectHandle other = bench.stage.Spawn("Other");
    const ObjectHandle root = bench.stage.bench.scene.GiveRoot(gate);
    REQUIRE(!root.IsNull());
    const ObjectHandle part = bench.AddPart<ExpandedReferenceProbe>();
    auto filled = bench.Edited().With<ExpandedReferenceProbe>(
        part, [&](ExpandedReferenceProbe& value) noexcept {
            CHECK(value.list.TryPushBack(WeakObjectRef<Object>(other)));
            CHECK(value.list.TryPushBack(WeakObjectRef<Object>(gate)));
            CHECK(value.keyed.FindOrAdd(int32{4}, WeakObjectRef<Object>(gate)));
            // Actor의 컴포넌트를 가리켜도 그 Actor를 지우면 빈다.
            value.link.target = WeakObjectRef<Object>(root);
        });
    REQUIRE(filled);

    REQUIRE(bench.Find(gate) == 3);
    for (const LevelScriptUse& use : bench.uses) {
        CHECK(use.object == part);
        CHECK(use.actor == gate);
        CHECK(!use.isSaved);
    }

    CHECK(bench.uses[0].field.View() == "list");
    CHECK(bench.uses[1].field.View() == "link");
    CHECK(bench.uses[2].field.View() == "keyed");
    REQUIRE(bench.Find(other) == 1);
    CHECK(bench.uses[0].field.View() == "list");
}

TEST(LevelScriptUses_FindsSavedReferences) {
    AssetEnv env;
    REQUIRE(env.Ready());
    UsesBench bench(env);
    const ObjectHandle gate = bench.stage.gate;
    const ObjectHandle other = bench.stage.Spawn("Other");
    const ObjectHandle part = bench.AddPart<EntityReferenceProbeComponent>();
    auto grown = bench.Edited().With<EntityReferenceProbeComponent>(
        part, [&](EntityReferenceProbeComponent& value) noexcept {
            for (int32 index = 0; index < 3; ++index) {
                CHECK(value.others.TryEmplaceBack(env.allocator));
                CHECK(value.keyed.FindOrAdd(index * 7, SoftEntityId(env.allocator)));
            }
        });
    REQUIRE(grown);
    // 빈 값은 자리가 아니다.
    CHECK(bench.Find(gate) == 0);

    bench.Set(part, "target", other);
    bench.Set(part, "others[0]", other);
    bench.Set(part, "others[2]", gate);
    bench.Set(part, "keyed[7]", gate);
    bench.Set(part, "keyed[14]", other);
    REQUIRE(bench.Find(gate) == 2);
    CHECK(bench.uses[0].isSaved && bench.uses[1].isSaved);
    CHECK(bench.uses[0].actor == gate && bench.uses[1].actor == gate);
    CHECK(bench.uses[0].field.View() == "others");
    CHECK(bench.IsAt(0, part, "others[2]"));
    CHECK(bench.uses[1].field.View() == "keyed");
    CHECK(bench.IsAt(1, part, "keyed[7]"));

    REQUIRE(bench.Find(other) == 3);
    CHECK(bench.IsAt(0, part, "target"));
    CHECK(bench.IsAt(1, part, "others[0]"));
    CHECK(bench.IsAt(2, part, "keyed[14]"));
}

// 가리키던 컴포넌트가 없어져도 Actor를 가리키는 값이 남아 있으므로 그 Actor의 참조다.
TEST(LevelScriptUses_FindsAReferenceToAMissingComponent) {
    AssetEnv env;
    REQUIRE(env.Ready());
    UsesBench bench(env);
    const ObjectHandle gate = bench.stage.gate;
    auto pointed = bench.Edited().AddComponent<EntityReferenceProbeComponent>(gate);
    REQUIRE(pointed);
    const ObjectHandle part = bench.AddPart<EntityReferenceProbeComponent>();
    bench.Set(part, "target", pointed.Value());
    REQUIRE(bench.Find(gate) == 1);

    REQUIRE(bench.Edited().DestroyComponent(pointed.Value()));
    REQUIRE(bench.Edited().Settle());
    PropertyPathBuffer path;
    REQUIRE(
        ParsePropertyPath(bench.Edited().Objects(), bench.Edited().Access(), part, "target", path));
    auto read = editor::ReadEntityReference(bench.Edited(), part, path.View(), env.allocator);
    REQUIRE(read && read.Value().isMissing);
    REQUIRE(bench.Find(gate) == 1);
    CHECK(bench.uses[0].isSaved && bench.uses[0].actor == gate);
}

// 파괴를 기다리는 객체의 값은 저장되지 않는다.
TEST(LevelScriptUses_SkipsObjectsThatAreNotSaved) {
    AssetEnv env;
    REQUIRE(env.Ready());
    UsesBench bench(env);
    const ObjectHandle gate = bench.stage.gate;
    const ObjectHandle part = bench.AddPart<EntityReferenceProbeComponent>();
    bench.Set(part, "target", gate);
    REQUIRE(bench.Find(gate) == 1);
    REQUIRE(bench.Edited().DestroyComponent(part));
    REQUIRE(bench.Edited().IsPendingDestroy(part));
    CHECK(bench.Find(gate) == 0);
    CHECK(bench.isComplete);
}

// 읽지 못한 값은 빼고 나머지를 찾는다.
TEST(LevelScriptUses_ReportsUnreadValues) {
    AssetEnv env;
    REQUIRE(env.Ready());
    UsesBench bench(env);
    const ObjectHandle gate = bench.stage.gate;
    bench.stage.Point(gate);
    const ObjectHandle part = bench.AddPart<CommandShapeProbeComponent>();
    auto filled = bench.Edited().With<CommandShapeProbeComponent>(
        part, [&](CommandShapeProbeComponent& value) noexcept {
            CHECK(value.payload.Emplace<reflection_fixture::InstancedDepth16>(
                env.types, bench.Edited().Objects().ObjectAllocator()));
        });
    REQUIRE(filled);
    REQUIRE(bench.Find(gate) == 1);
    CHECK(bench.uses[0].object == bench.stage.bench.Script());
    CHECK(!bench.isComplete);
}

} // namespace level_script_uses_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
