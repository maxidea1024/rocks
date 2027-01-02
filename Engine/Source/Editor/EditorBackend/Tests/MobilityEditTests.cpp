#include <Base/Compiler.h>

// 컴포넌트의 Mobility를 고치는 시험이다(Docs/Design/WorldEditing.ko.md 3.1절 6항). 값 명령 하나가
// 부모와 자식의 값을 맞추고, Static이 될 수 없는 부모에서는 떼고, 되돌리기 하나로 모두 돌아온다.
#if ROCKS_WITH_EDITOR_DATA

#include "EditorLevelSessionTestSupport.h"

#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/ComponentActions.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Object/PropertyPath.h>
#include <TestSupport/Test.h>
#include <World/Lights/PointLight.generated.h>
#include <World/Lights/PointLight.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

using namespace rocks;

namespace mobility_edit_tests_file {

using asset_test::AssetEnv;
using asset_test::FixedId;
using editor::CommandResult;
using editor::ComponentActions;
using editor_level_session_test::LevelScene;
using editor_level_session_test::MainLevelId;

namespace {

constexpr ComponentMobility Static = ComponentMobility::Static;
constexpr ComponentMobility Stationary = ComponentMobility::Stationary;
constexpr ComponentMobility Movable = ComponentMobility::Movable;

// 열린 레벨의 Actor 하나다. 컴포넌트를 줄지어 붙인다.
struct MobilityScene {
    explicit MobilityScene(AssetEnv& env) noexcept : scene(env), allocator(env.allocator) {
    }

    bool Start(AssetEnv& env) noexcept {
        if (!scene.Start(env) || !scene.levels->Open(FixedId(MainLevelId))) {
            return false;
        }

        actor = scene.Spawn();
        return !actor.IsNull();
    }

    World& Level() noexcept {
        return *scene.levels->GetWorld();
    }

    editor::WorldDocument& Document() noexcept {
        return *scene.levels->Document();
    }

    template <class T>
    ObjectHandle Add(ObjectHandle parent, ComponentMobility mobility) noexcept {
        const CommandResult added = ComponentActions::Add(
            {.allocator = &allocator,
             .world = &Level(),
             .document = &Document(),
             .commands = &scene.levels->Commands(),
             .structure = &scene.levels->StructureCommands()},
            Document().Revision(), {.actor = actor, .type = ObjectTypeIdOf<T>(), .parent = parent});
        CHECK(added.IsSuccess());
        CHECK(Level().With<SceneComponent>(
            added.created, [mobility](SceneComponent& c) noexcept { c.SetMobility(mobility); }));
        return added.created;
    }

    CommandResult Set(Span<const ObjectHandle> targets, ComponentMobility mobility) noexcept {
        PropertyPathBuffer path;
        ObjectRegistry& registry = Document().History().Registry();
        const ObjectAccessContext& access = Document().History().Access();
        CHECK(ParsePropertyPath(registry, access, targets[0], SceneComponent::MobilityFieldName,
                                path));
        FieldValue value(allocator);
        value.kind = ValueKind::Enum;
        value.type = GeneratedType<ComponentMobility>::Id();
        value.signedInteger = static_cast<int64>(mobility);
        return scene.levels->Commands().SetProperty(scene.Header(), targets, path.View(), value);
    }

    CommandResult Set(ObjectHandle target, ComponentMobility mobility) noexcept {
        return Set(Span<const ObjectHandle>(&target, 1), mobility);
    }

    bool Is(ObjectHandle component, ComponentMobility expected) noexcept {
        auto read = Level().With<SceneComponent>(
            component, [](SceneComponent& c) noexcept { return c.Mobility(); });
        return read && read.Value() == expected;
    }

    ObjectHandle ParentOf(ObjectHandle component) noexcept {
        auto read = Level().With<SceneComponent>(
            component, [](SceneComponent& c) noexcept { return c.Parent(); });
        return read ? read.Value() : ObjectHandle{};
    }

    LevelScene scene;
    Allocator& allocator;
    ObjectHandle actor{};
};

} // namespace

TEST(MobilityEdit_MovableRaisesDescendants) {
    AssetEnv env;
    REQUIRE(env.Ready());
    MobilityScene scene(env);
    REQUIRE(scene.Start(env));
    const ObjectHandle root = scene.Add<SceneComponent>({}, Static);
    const ObjectHandle child = scene.Add<SceneComponent>(root, Static);
    const ObjectHandle leaf = scene.Add<StaticMeshComponent>(child, Static);

    const usize records = scene.Document().History().UndoCount();
    const CommandResult set = scene.Set(child, Movable);
    REQUIRE(set.IsSuccess());
    CHECK(set.sideEffects.mobilityChanges == 1u);
    CHECK(scene.Is(root, Static) && scene.Is(child, Movable) && scene.Is(leaf, Movable));
    CHECK(scene.Document().History().UndoCount() == records + 1);
    REQUIRE(scene.Document().History().Undo());
    CHECK(scene.Is(child, Static) && scene.Is(leaf, Static));
    REQUIRE(scene.Document().History().Redo());
    CHECK(scene.Is(child, Movable) && scene.Is(leaf, Movable));

    // 같은 값은 아무것도 바꾸지 않는다.
    const CommandResult same = scene.Set(child, Movable);
    CHECK(same.IsSuccess() && same.sideEffects.mobilityChanges == 0u);
    CHECK(scene.Document().History().UndoCount() == records + 1);
}

TEST(MobilityEdit_StationaryMatchesBothWays) {
    AssetEnv env;
    REQUIRE(env.Ready());
    MobilityScene scene(env);
    REQUIRE(scene.Start(env));
    const ObjectHandle root = scene.Add<SceneComponent>({}, Movable);
    const ObjectHandle middle = scene.Add<SceneComponent>(root, Movable);
    const ObjectHandle plain = scene.Add<SceneComponent>(middle, Movable);

    REQUIRE(scene.Set(middle, Stationary).IsSuccess());
    CHECK(scene.Is(root, Stationary) && scene.Is(middle, Stationary));
    // 자식은 부모보다 더 움직여도 된다.
    CHECK(scene.Is(plain, Movable));

    REQUIRE(scene.Set(plain, Static).IsSuccess());
    CHECK(scene.Is(root, Static) && scene.Is(middle, Static) && scene.Is(plain, Static));

    // Static인 자식을 올린다. 스태틱 메시는 Movable이다.
    const ObjectHandle mesh = scene.Add<StaticMeshComponent>(middle, Static);
    const CommandResult set = scene.Set(middle, Stationary);
    REQUIRE(set.IsSuccess());
    CHECK(scene.Is(root, Static) && scene.Is(plain, Stationary) && scene.Is(mesh, Movable));
    CHECK(set.sideEffects.mobilityChanges == 2u);
}

TEST(MobilityEdit_StaticMeshAncestorBecomesStatic) {
    AssetEnv env;
    REQUIRE(env.Ready());
    MobilityScene scene(env);
    REQUIRE(scene.Start(env));
    const ObjectHandle root = scene.Add<SceneComponent>({}, Movable);
    const ObjectHandle mesh = scene.Add<StaticMeshComponent>(root, Movable);
    const ObjectHandle child = scene.Add<SceneComponent>(mesh, Movable);

    REQUIRE(scene.Set(child, Stationary).IsSuccess());
    // 스태틱 메시가 Static이므로 그 위도 Static이다.
    CHECK(scene.Is(child, Stationary) && scene.Is(mesh, Static) && scene.Is(root, Static));
}

TEST(MobilityEdit_StaticDetachesFromSkeletalMesh) {
    AssetEnv env;
    REQUIRE(env.Ready());
    MobilityScene scene(env);
    REQUIRE(scene.Start(env));
    const ObjectHandle body = scene.Add<SkeletalMeshComponent>({}, Movable);
    const ObjectHandle holder = scene.Add<SceneComponent>(body, Movable);
    const ObjectHandle lamp = scene.Add<SceneComponent>(holder, Movable);

    // 바로 위가 아닌 조상이면 그 바로 아래에서 뗀다.
    const CommandResult set = scene.Set(lamp, Static);
    REQUIRE(set.IsSuccess());
    CHECK(scene.Is(lamp, Static) && scene.Is(holder, Static) && scene.Is(body, Movable));
    CHECK(scene.ParentOf(lamp) == holder);
    CHECK(scene.ParentOf(holder).IsNull());
    CHECK(set.sideEffects.mobilityChanges == 1u && set.sideEffects.detachedCount == 1u);
    CHECK(set.sideEffects.detached == holder && set.sideEffects.detachedFrom == body);

    REQUIRE(scene.Document().History().Undo());
    CHECK(scene.ParentOf(holder) == body);
    CHECK(scene.Is(lamp, Movable) && scene.Is(holder, Movable));
}

TEST(MobilityEdit_SeveralTargetsAreOneRecord) {
    AssetEnv env;
    REQUIRE(env.Ready());
    MobilityScene scene(env);
    REQUIRE(scene.Start(env));
    const ObjectHandle root = scene.Add<SceneComponent>({}, Static);
    const ObjectHandle child = scene.Add<SceneComponent>(root, Static);
    const ObjectHandle leaf = scene.Add<SceneComponent>(child, Static);

    const usize records = scene.Document().History().UndoCount();
    const ObjectHandle targets[] = {leaf, root};
    const CommandResult set = scene.Set(targets, Movable);
    REQUIRE(set.IsSuccess());
    CHECK(set.sideEffects.mobilityChanges == 1u);
    CHECK(scene.Is(root, Movable) && scene.Is(child, Movable) && scene.Is(leaf, Movable));
    CHECK(scene.Document().History().UndoCount() == records + 1);
}

} // namespace mobility_edit_tests_file

#endif
