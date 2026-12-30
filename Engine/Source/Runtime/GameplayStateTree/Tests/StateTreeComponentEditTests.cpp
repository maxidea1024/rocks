#include "StateTreeComponentAssetTestSupport.h"

#include <Base/Compiler.h>
#include <GameplayStateTree/StateTreeAiComponent.generated.h>
#include <GameplayStateTree/StateTreeAiComponent.h>
#include <Gameplay/Ai/BrainComponent.generated.h>
#include <Object/PropertyPath.h>
#include <World/Tests/ComponentEditTestSupport.h>

// StateTreeComponent의 필드 편집 시험이다(Docs/Design/StateTree 12.11절 — CR8): 편집과 undo의 다시
// 로드, 도는 동안의 거부, 표의 상한.
#if ROCKS_WITH_EDITOR_DATA
namespace rocks::test {

namespace state_tree_component_edit_tests_file {

namespace {

using namespace gameplay_state_tree_test;
using component_edit_test_support::BrokenEditFields;
using component_edit_test_support::ComponentEditTarget;
using component_edit_test_support::EditRecorder;
using component_edit_test_support::NotifiedEdit;

constexpr const char* FieldsWithoutApply[] = {"startLogicAutomatically_"};
constexpr const char* RunningWarning =
    "State Tree ({Asset}) of actor {Owner} is running and can't be changed";

ComponentEditTarget TargetOf(AssetBrainScene& scene) noexcept {
    World& world = scene.world.Current();
    return {&world, &world.Objects().Types(), &scene.world.allocator, scene.brain,
            GeneratedType<StateTreeComponent>::Id()};
}

bool Stop(AssetBrainScene& scene) noexcept {
    return scene.On([](StateTreeComponent& component) noexcept {
        component.StopLogic("test");
        return !component.IsRunning();
    });
}

// 로드를 끝내고 처음부터 시작한다.
bool RestartsAt(AssetBrainScene& scene, StringView path) noexcept {
    if (!scene.Settle()) {
        return false;
    }

    scene.Start();
    return scene.PathIs(path);
}

// 배열 원소 하나를 복제하는 편집이다(Inspector의 원소 메뉴와 같은 길).
struct DuplicateElement {
    World* world = nullptr;
    PropertyPath path;

    static EditWrite Write(void* user, ObjectHandle object, uint32) noexcept {
        const auto& self = *static_cast<const DuplicateElement*>(user);
        auto added =
            PathDuplicateElement(self.world->Objects(), self.world->Access(), object, self.path);
        return added ? EditWrite{EditWriteState::Written, true, ErrorCode::None}
                     : EditWrite{EditWriteState::NotWritten, false, added.Error()};
    }
};

} // namespace

TEST(StateTreeComponentEdit_EveryEditFieldHasASetter) {
    AssetBrainScene scene;
    REQUIRE(scene.Open() && scene.SpawnTree(GuardTree));
    ComponentEditTarget target = TargetOf(scene);
    CHECK(BrokenEditFields<StateTreeComponent>(target, FieldsWithoutApply) == 0);
    CHECK(BrokenEditFields<StateTreeAiComponent>(target, FieldsWithoutApply) == 0);
}

TEST(StateTreeComponentEdit_ReloadsTheTree) {
    AssetBrainScene scene;
    REQUIRE(scene.Open() && scene.SpawnTree(GuardTree) && scene.Settle());
    CHECK(scene.PathIs("Root.Low"));
    ComponentEditTarget target = TargetOf(scene);
    CHECK(!target.CanEdit("stateTree.asset"));
    CHECK(target.CanEdit("linkedStateTreeOverrides"));
    REQUIRE(Stop(scene));
    CHECK(target.CanEdit("stateTree.asset"));

    EditRecorder recorder(target);
    REQUIRE(target.EditAsset("stateTree.asset", TreeAsset(CallerTree)));
    CHECK(!scene.Pending());
    scene.world.Current().FlushDeferredEditEffects();
    CHECK(scene.Pending());
    CHECK(RestartsAt(scene, "Root.Call.Root.Low"));

    // 도는 동안의 undo는 다음 시작이 옮긴다.
    REQUIRE(recorder.ready && recorder.Undo());
    scene.world.Current().FlushDeferredEditEffects();
    CHECK(scene.Running() && !scene.Pending() && scene.PathIs("Root.Call.Root.Low"));
    CHECK(scene.logs.Count(LogLevel::Warning, RunningWarning) == 1);
    // 다른 필드의 편집은 같은 Warning을 되풀이하지 않는다.
    REQUIRE(target.Edit("startLogicAutomatically", false));
    REQUIRE(scene.Override("Game.Mode", ArcherTree));
    REQUIRE(target.EditAsset("linkedStateTreeOverrides[0].reference.asset", TreeAsset(GuardTree)));
    scene.world.Current().FlushDeferredEditEffects();
    CHECK(scene.logs.Count(LogLevel::Warning, RunningWarning) == 1);
    REQUIRE(Stop(scene));
    scene.Start();
    CHECK(!scene.Running() && scene.Pending());
    REQUIRE(scene.Settle());
    CHECK(scene.PathIs("Root.Low"));
}

// 편집한 바로 뒤에 시작해도 옛 tree로 시작하지 않는다.
TEST(StateTreeComponentEdit_StartsWithTheEditedTree) {
    AssetBrainScene scene;
    REQUIRE(scene.Open() && scene.SpawnTree(GuardTree) && scene.Settle() && Stop(scene));
    ComponentEditTarget target = TargetOf(scene);
    REQUIRE(target.EditAsset("stateTree.asset", TreeAsset(CallerTree)));
    scene.Start();
    CHECK(!scene.Running() && scene.Pending());
    REQUIRE(scene.Settle());
    CHECK(scene.PathIs("Root.Call.Root.Low"));
}

// 코드가 둔 tree는 에셋을 고르지 않은 편집이 지우지 않는다.
TEST(StateTreeComponentEdit_KeepsATreeFromCode) {
    AssetBrainScene scene;
    REQUIRE(scene.Open() && scene.SpawnTree(GuardTree) && scene.Settle() && Stop(scene));
    ComponentEditTarget target = TargetOf(scene);
    EditRecorder recorder(target);
    REQUIRE(target.EditAsset("stateTree.asset", AssetId{}));
    scene.world.Current().FlushDeferredEditEffects();
    const auto hasTree = [&]() noexcept {
        return scene.On([](StateTreeComponent& component) noexcept {
            return component.Tree().Get() != nullptr;
        });
    };
    CHECK(!hasTree());
    REQUIRE(recorder.ready && recorder.Undo());
    scene.world.Current().FlushDeferredEditEffects();
    REQUIRE(scene.Settle());
    CHECK(hasTree());

    REQUIRE(scene.On([](StateTreeComponent& component) noexcept {
        const SharedPtr<const StateTreeTemplate> tree = component.Tree();
        return component.SetStateTree(tree).IsOk() && component.Reference().asset.IsNull();
    }));
    REQUIRE(target.EditAsset("stateTree.asset", TreeAsset(CallerTree)));
    REQUIRE(target.EditAsset("stateTree.asset", AssetId{}));
    scene.world.Current().FlushDeferredEditEffects();
    CHECK(hasTree());

    // 실행 중 API로 비우면 코드가 둔 것도 비운다.
    REQUIRE(scene.On([&](StateTreeComponent& component) noexcept {
        return component.SetStateTreeReference(StateTreeSoftReference(scene.world.allocator))
            .IsOk();
    }));
    CHECK(!hasTree());
}

// 바꾸기의 알림을 들은 쪽이 시작하면 바꾼 뒤의 tree로 시작한다. 그 안에서 다시 바꾸지는 못한다.
TEST(StateTreeComponentEdit_StartsAfterTheNotification) {
    AssetBrainScene scene;
    REQUIRE(scene.Open() && scene.SpawnTree(CallerTree) && scene.Settle() && Stop(scene));
    SharedPtr<const StateTreeTemplate> code;
    REQUIRE(scene.On([&](StateTreeComponent& component) noexcept {
        code = component.Tree();
        return static_cast<bool>(code);
    }));
    REQUIRE(scene.On([&](StateTreeComponent& component) noexcept {
        StateTreeSoftReference guard(scene.world.allocator);
        return scene.Refer(GuardTree, guard) && component.SetStateTreeReference(guard).IsOk();
    }));
    REQUIRE(scene.Settle());

    World& world = scene.world.Current();
    uint32 heard = 0;
    auto watch = world.Objects().TrySubscribeAll(
        world.Access(), scene.brain,
        FieldChangeDelegate::CreateLambda([&](ObjectHandle, Guid) noexcept {
            ++heard;
            CHECK(scene.On([](StateTreeComponent& component) noexcept {
                CHECK(component.SetStateTree({}).Error() == ErrorCode::Busy);
                component.StartLogic();
                return !component.IsRunning();
            }));
        }));
    REQUIRE(watch);
    REQUIRE(scene.On([&](StateTreeComponent& component) noexcept {
        return component.SetStateTree(code).IsOk() && component.IsRunning();
    }));
    CHECK(heard == 1);
    // 부를 에셋의 template은 주지 않았다.
    CHECK(scene.PathIs("Root.Fallback"));
    CHECK(world.Objects().Unsubscribe(world.Access(), watch.Value()));
}

TEST(StateTreeComponentEdit_ReloadsTheOverrides) {
    AssetBrainScene scene;
    REQUIRE(scene.Open() && scene.SpawnTree(CallerTree) && scene.Settle());
    REQUIRE(scene.Override("Game.Mode", ArcherTree));
    CHECK(RestartsAt(scene, "Root.Call.Bow.Low"));
    ComponentEditTarget target = TargetOf(scene);
    EditRecorder recorder(target);
    // 도는 동안에도 바꿀 수 있고, 다음에 들어가는 상태부터 쓴다.
    REQUIRE(target.EditAsset("linkedStateTreeOverrides[0].reference.asset", TreeAsset(GuardTree)));
    scene.world.Current().FlushDeferredEditEffects();
    CHECK(scene.Pending() && scene.PathIs("Root.Call.Bow.Low"));
    CHECK(RestartsAt(scene, "Root.Call.Root.Low"));
    REQUIRE(recorder.ready && recorder.Undo());
    scene.world.Current().FlushDeferredEditEffects();
    CHECK(RestartsAt(scene, "Root.Call.Bow.Low"));

    // 실행 중 API는 편집이 남긴 다시 로드를 대신한다.
    REQUIRE(target.EditAsset("linkedStateTreeOverrides[0].reference.asset", TreeAsset(GuardTree)));
    REQUIRE(scene.Override("Game.Mode", ArcherTree));
    CHECK(RestartsAt(scene, "Root.Call.Bow.Low"));
}

// 실행 중 API가 낸 통지 안의 편집은 그 API의 뒷일에 묻히지 않는다. 마지막에 쓴 필드 값대로 돈다.
TEST(StateTreeComponentEdit_KeepsAnEditMadeInsideANotification) {
    AssetBrainScene scene;
    REQUIRE(scene.Open() && scene.SpawnTree(GuardTree) && scene.Settle() && Stop(scene));
    ComponentEditTarget target = TargetOf(scene);
    {
        // 코드가 tree를 두는 동안 다른 에셋을 고른다.
        NotifiedEdit nested(target, "stateTree", [&]() noexcept {
            return target.EditAsset("stateTree.asset", TreeAsset(CallerTree));
        });
        REQUIRE(scene.On([](StateTreeComponent& component) noexcept {
            const SharedPtr<const StateTreeTemplate> tree = component.Tree();
            return component.SetStateTree(tree).IsOk();
        }));
        CHECK(nested.Edited());
    }

    scene.world.Current().FlushDeferredEditEffects();
    CHECK(RestartsAt(scene, "Root.Call.Root.Low"));

    // 항목을 더하는 동안 앞 항목의 에셋을 바꾼다.
    REQUIRE(scene.Override("Game.Mode", ArcherTree));
    CHECK(RestartsAt(scene, "Root.Call.Bow.Low"));
    {
        NotifiedEdit nested(target, "linkedStateTreeOverrides", [&]() noexcept {
            return target.EditAsset("linkedStateTreeOverrides[0].reference.asset",
                                    TreeAsset(GuardTree));
        });
        REQUIRE(scene.On([&](StateTreeComponent& component) noexcept {
            Array<StateTreeSoftReferenceOverride> list(scene.world.allocator);
            for (uint32 index = 0; index < 2; ++index) {
                StateTreeSoftReferenceOverride item(scene.world.allocator);
                item.stateTag = scene.tags.Of("Game.Mode");
                if (!scene.Refer(ArcherTree, item.reference) || !list.TryPushBack(Move(item))) {
                    return false;
                }
            }

            return component.SetLinkedStateTreeOverrides(list.View()).IsOk();
        }));
        CHECK(nested.Edited());
    }

    scene.world.Current().FlushDeferredEditEffects();
    CHECK(RestartsAt(scene, "Root.Call.Root.Low"));
}

// 가득 찬 표에 항목을 더한 편집은 마지막 항목을 버린다.
TEST(StateTreeComponentEdit_DropsOverridesOverTheLimit) {
    AssetBrainScene scene;
    REQUIRE(scene.Open() && scene.SpawnTree(CallerTree) && scene.Settle());
    REQUIRE(scene.On([&](StateTreeComponent& component) noexcept {
        Array<StateTreeSoftReferenceOverride> list(scene.world.allocator);
        for (uint32 index = 0; index < ComponentStateTreeOverrideSlotCount; ++index) {
            StateTreeSoftReferenceOverride item(scene.world.allocator);
            item.stateTag = scene.tags.Of("Game.Mode");
            if (!scene.Refer(index == 0 ? ArcherTree : GuardTree, item.reference) ||
                !list.TryPushBack(Move(item))) {
                return false;
            }
        }

        return component.SetLinkedStateTreeOverrides(list.View()).IsOk();
    }));
    REQUIRE(scene.Settle());

    ComponentEditTarget target = TargetOf(scene);
    PropertyPathBuffer container;
    PropertyPathBuffer first;
    REQUIRE(target.PathOf("linkedStateTreeOverrides", container) &&
            target.PathOf("linkedStateTreeOverrides[0]", first));
    DuplicateElement duplicate{target.world, first.View()};
    const EditItem items[] = {{container.View(), EditChangeKind::ElementDuplicated, 0}};
    const ObjectHandle objects[] = {scene.brain};
    auto edited =
        EditObjects(target.world->Objects(), target.world->Access(),
                    {objects, items, EditOrigin::User}, &DuplicateElement::Write, &duplicate);
    REQUIRE(edited && edited.Value().written == 1);
    CHECK(scene.On([](StateTreeComponent& component) noexcept {
        const Span<const StateTreeSoftReferenceOverride> kept =
            component.LinkedStateTreeOverrides();
        return kept.Size() == ComponentStateTreeOverrideSlotCount &&
               kept[1].reference.asset.asset == TreeAsset(ArcherTree) &&
               kept[kept.Size() - 1].reference.asset.asset == TreeAsset(GuardTree);
    }));
    scene.world.Current().FlushDeferredEditEffects();
    CHECK(RestartsAt(scene, "Root.Call.Bow.Low"));
}

} // namespace state_tree_component_edit_tests_file

} // namespace rocks::test
#endif
