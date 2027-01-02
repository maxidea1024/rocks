#include <AssetRuntime/AssetDiagnosticCode.h>
#include <World/Actor.generated.h>
#include <World/RootTransformSaveSwap.h>
#include <World/SceneComponent.generated.h>
#include "PrefabSaveTestScene.h"

// 원점을 주고 저장하기 시험이다(Docs/Design/Prefab/42-Pf10gMakePrefab.ko.md 16.45.21절 M1): 레벨에
// 놓인 Actor를 pivot 기준의 prefab으로 저장하고 pivot에 놓으면 모든 component의 World 자리가 처음과
// 같다. 편집 World는 저장 앞뒤로 같고, 밖의 부모에 붙은 root는 떼어 저장한다.
namespace rocks::prefab_placement_test::save_space_file {

namespace {

using namespace save_test;

constexpr double Tolerance = 1.0e-6;
constexpr double HalfRightAngle = 0.70710678118654752440;
constexpr Vec3d Pivot(500.0, -200.0, 30.0);
// 시험이 component마다 주는 NodeGuid의 윗자리다.
constexpr uint64 ComponentGuidHigh = 0x53504143ull;
constexpr usize MaxComponents = 8;

// component마다 같은 NodeGuid를 준다.
struct ComponentGuids {
    ObjectHandle handles[MaxComponents];
    usize count = 0;

    static Result<Guid> Lookup(ObjectHandle node, void* user) noexcept {
        auto* self = static_cast<ComponentGuids*>(user);
        for (usize index = 0; index < self->count; ++index) {
            if (self->handles[index] == node) {
                return Result<Guid>::Success(Guid{ComponentGuidHigh, index + 1});
            }
        }

        if (self->count == MaxComponents) {
            return Result<Guid>::Failure(ErrorCode::CapacityExceeded);
        }

        self->handles[self->count++] = node;
        return Result<Guid>::Success(Guid{ComponentGuidHigh, self->count});
    }

    PrefabNodeGuids Guids() noexcept {
        return PrefabNodeGuids{&ComponentGuids::Lookup, this};
    }
};

struct RootedActor {
    ObjectHandle actor{};
    ObjectHandle root{};
};

// root component가 relative에 있는 Actor다.
RootedActor MakeActor(SaveScene& save, const Transform& relative) noexcept {
    World& world = *save.side.world;
    RootedActor made;
    made.actor = save.Spawn<Actor>();
    auto root = world.AddComponent<SceneComponent>(made.actor);
    CHECK(root);
    if (!root) {
        return made;
    }

    made.root = root.Value();
    auto rooted = world.With<Actor>(made.actor, [&](Actor& value) noexcept {
        return value.SetRootComponent(made.root).IsOk();
    });
    CHECK(rooted && rooted.Value());
    auto placed = world.With<SceneComponent>(made.root, [&](SceneComponent& value) noexcept {
        return value.SetRelativeTransform(relative).IsOk();
    });
    CHECK(placed && placed.Value());
    return made;
}

// 상대 값을 지킨 채 붙인다.
void Attach(World& world, ObjectHandle child, ObjectHandle parent) noexcept {
    const Transform relative =
        world
            .With<SceneComponent>(
                child, [](SceneComponent& value) noexcept { return value.RelativeTransform(); })
            .Value();
    auto attached = world.With<SceneComponent>(child, [&](SceneComponent& value) noexcept {
        return value.AttachTo(parent).IsOk() && value.SetRelativeTransform(relative).IsOk();
    });
    REQUIRE(attached && attached.Value());
}

Mat4d WorldOf(World& world, ObjectHandle component) noexcept {
    auto matrix = world.With<SceneComponent>(
        component, [](SceneComponent& value) noexcept { return value.WorldMatrix(); });
    CHECK(matrix);
    return matrix ? matrix.Value() : Mat4d{};
}

bool Same(const Mat4d& left, const Mat4d& right) noexcept {
    return left.Equals(right, Tolerance);
}

// 저장 앞뒤로 같아야 하는 component 값이다.
struct ComponentState {
    Transform relative;
    ObjectHandle parent{};
    bool absolute = false;
};

ComponentState StateOf(World& world, ObjectHandle component) noexcept {
    ComponentState state;
    CHECK(world.With<SceneComponent>(component, [&](SceneComponent& value) noexcept {
        state.relative = value.RelativeTransform();
        state.parent = value.Parent();
        state.absolute =
            value.IsAbsoluteLocation() || value.IsAbsoluteRotation() || value.IsAbsoluteScale();
    }));
    return state;
}

bool Same(const ComponentState& left, const ComponentState& right) noexcept {
    return left.relative.ToMatrix().Equals(right.relative.ToMatrix(), 0.0) &&
           left.parent == right.parent && left.absolute == right.absolute;
}

// 저장한 객체 object의 prefab 안 NodeGuid다.
Guid NodeOf(const Array<PrefabSavedNode>& nodes, ObjectHandle object) noexcept {
    for (const PrefabSavedNode& saved : nodes) {
        if (saved.object == object) {
            CHECK(saved.address.instancePath.IsEmpty());
            return saved.address.node;
        }
    }

    CHECK(false);
    return Guid{};
}

Transform Turned(const Vec3d& translation, const Vec3d& scale) noexcept {
    Transform value;
    value.translation = translation;
    value.rotation = Quatd(0.0, 0.0, HalfRightAngle, HalfRightAngle);
    value.scale = scale;
    return value;
}

PrefabSaveInput SpaceInput(SaveScene& save, ComponentGuids& guids, Span<const ObjectHandle> roots,
                           Array<PrefabSavedNode>& nodes,
                           Span<const PrefabInstanceId> nested = {}) noexcept {
    PrefabSaveInput input = save.Input(nested, roots);
    input.guids = guids.Guids();
    input.space = PrefabSaveSpace{Pivot};
    input.savedNodes = &nodes;
    return input;
}

} // namespace

// 세 Actor: 혼자 있는 것, 그것에 붙은 것, 돌고 커진 밖의 부모에 붙은 것. pivot에 놓으면 World
// 자리가 모두 같고, 원래 Actor의 값은 저장 뒤에도 그대로다.
TEST(PrefabSaveSpace_PlacedAtPivotMatchesWorld) {
    SaveScene save("prefab-save-space");
    REQUIRE(save.ready);
    World& world = *save.side.world;
    const RootedActor alone =
        MakeActor(save, Turned(Vec3d(520.0, -180.0, 30.0), Vec3d(1.0, 2.0, 3.0)));
    const RootedActor child = MakeActor(save, At(10.0, 0.0, 5.0));
    Attach(world, child.root, alone.root);
    const RootedActor outside =
        MakeActor(save, Turned(Vec3d(100.0, 50.0, 0.0), Vec3d(2.0, 2.0, 2.0)));
    const RootedActor held = MakeActor(save, At(30.0, 40.0, 0.0));
    Attach(world, held.root, outside.root);
    const RootedActor made[] = {alone, child, held};
    const ObjectHandle roots[] = {alone.actor, child.actor, held.actor};
    REQUIRE(world.Settle());
    Mat4d before[3];
    ComponentState states[3];
    for (usize index = 0; index < 3; ++index) {
        before[index] = WorldOf(world, made[index].root);
        states[index] = StateOf(world, made[index].root);
    }

    ComponentGuids guids;
    Array<PrefabSavedNode> nodes(save.scene.env.allocator);
    REQUIRE(save.Save(SpaceInput(save, guids, roots, nodes)));
    CHECK(nodes.Size() == 6);
    for (usize index = 0; index < 3; ++index) {
        CHECK(Same(StateOf(world, made[index].root), states[index]));
        CHECK(Same(WorldOf(world, made[index].root), before[index]));
    }

    auto placed = save.Place(ThirdInstance, OuterId, At(Pivot.x, Pivot.y, Pivot.z));
    REQUIRE(placed);
    REQUIRE(world.Settle());
    ObjectHandle copies[3];
    for (usize index = 0; index < 3; ++index) {
        auto copy =
            FindPrefabNode(*save.side.prefabs, placed.Value(), NodeOf(nodes, made[index].root));
        REQUIRE(copy);
        copies[index] = copy.Value();
        CHECK(!(copies[index] == made[index].root));
        CHECK(Same(WorldOf(world, copies[index]), before[index]));
    }

    // 안의 부착은 사본끼리 이어지고, 밖의 부착은 저장하지 않는다.
    CHECK(StateOf(world, copies[1]).parent == copies[0]);
    CHECK(StateOf(world, copies[2]).parent.IsNull());
}

// 밖의 부모에 붙고 절대 표지가 켜진 root는 표지 없이 저장된다. 남으면 배치의 자리를 따르지 않는다.
TEST(PrefabSaveSpace_AbsoluteRootFollowsPlacement) {
    SaveScene save("prefab-save-space-absolute");
    REQUIRE(save.ready);
    World& world = *save.side.world;
    const RootedActor outside = MakeActor(save, At(1000.0, 0.0, 0.0));
    const RootedActor held = MakeActor(save, At(510.0, -200.0, 30.0));
    Attach(world, held.root, outside.root);
    auto absolute = world.With<SceneComponent>(held.root, [](SceneComponent& value) noexcept {
        return value.SetAbsolute(true, false, false).IsOk();
    });
    REQUIRE(absolute && absolute.Value());
    const ObjectHandle roots[] = {held.actor};
    ComponentGuids guids;
    Array<PrefabSavedNode> nodes(save.scene.env.allocator);
    REQUIRE(save.Save(SpaceInput(save, guids, roots, nodes)));
    CHECK(StateOf(world, held.root).absolute);

    auto placed = save.Place(ThirdInstance, OuterId, At(0.0, 7.0, 0.0));
    REQUIRE(placed);
    auto copy = FindPrefabNode(*save.side.prefabs, placed.Value(), NodeOf(nodes, held.root));
    REQUIRE(copy);
    CHECK(!StateOf(world, copy.Value()).absolute);
    const Vec3d location = WorldOf(world, copy.Value()).GetTranslation();
    CHECK(location.Equals(Vec3d(10.0, 7.0, 0.0), Tolerance));
}

// 축마다 크기가 다른 밖의 부모 아래에서 돌면 기울어진다. 모양을 바꿔 저장하지 않고 거부한다.
TEST(PrefabSaveSpace_ShearedRootIsRefused) {
    SaveScene save("prefab-save-space-shear");
    REQUIRE(save.ready);
    World& world = *save.side.world;
    Transform stretched;
    stretched.scale = Vec3d(1.0, 4.0, 1.0);
    const RootedActor outside = MakeActor(save, stretched);
    Transform tilted;
    auto yaw = Quatd::TryFromAxisAngle(Vec3d(0.0, 0.0, 1.0), 0.5);
    REQUIRE(yaw);
    tilted.rotation = yaw.Value();
    const RootedActor held = MakeActor(save, tilted);
    Attach(world, held.root, outside.root);
    const ComponentState before = StateOf(world, held.root);
    const ObjectHandle roots[] = {held.actor};
    ComponentGuids guids;
    Array<PrefabSavedNode> nodes(save.scene.env.allocator);
    CheckRefused(save, SpaceInput(save, guids, roots, nodes), OuterId, ErrorCode::Unsupported,
                 AssetDiagnosticCode::PrefabTransformShear, "sheared root");
    CHECK(nodes.IsEmpty());
    CHECK(Same(StateOf(world, held.root), before));
}

// 중첩의 자리도 pivot을 뺀 값이고, 그 노드의 주소는 중첩 경로를 지닌다.
TEST(PrefabSaveSpace_NestedPlacementIsMoved) {
    SaveScene save("prefab-save-space-nested");
    REQUIRE(save.ready);
    auto nested = save.Place(FirstInstance, PrefabId, At(510.0, -190.0, 40.0));
    REQUIRE(nested);
    const PrefabInstanceId ids[] = {nested.Value()};
    ComponentGuids guids;
    Array<PrefabSavedNode> nodes(save.scene.env.allocator);
    REQUIRE(save.Save(SpaceInput(save, guids, {}, nodes, ids)));
    const PrefabAsset* asset = save.Asset(OuterId);
    REQUIRE(asset != nullptr);
    REQUIRE(asset->nested.Size() == 1);
    CHECK(asset->nested[0].transform.translation.Equals(Vec3d(10.0, 10.0, 10.0), Tolerance));
    CHECK(nodes.Size() == LeafNodes);
    for (const PrefabSavedNode& saved : nodes) {
        REQUIRE(saved.address.instancePath.Size() == 1);
        CHECK(saved.address.instancePath[0] == FirstInstance);
    }

    // 놓은 인스턴스는 옮겨지지 않았다.
    const PrefabInstanceRecord* record = save.side.prefabs->FindInstance(nested.Value());
    REQUIRE(record != nullptr);
    CHECK(record->transform.translation.Equals(Vec3d(510.0, -190.0, 40.0), 0.0));
}

// 고른 인스턴스의 노드에 붙은 본문 Actor는 떼지 않고 거부한다. 중첩과 본문의 부착은 저장할 수 없다.
TEST(PrefabSaveSpace_BodyAttachedToNestedIsRefused) {
    SaveScene save("prefab-save-space-attached");
    REQUIRE(save.ready);
    World& world = *save.side.world;
    auto nested = save.Place(FirstInstance, PrefabId, At(0.0, 0.0, 0.0));
    REQUIRE(nested);
    const PrefabInstanceRecord* record = save.side.prefabs->FindInstance(nested.Value());
    REQUIRE(record != nullptr);
    REQUIRE(!record->actors.IsEmpty());
    auto parent = world.With<Actor>(record->actors[0],
                                    [](Actor& value) noexcept { return value.RootComponent(); });
    REQUIRE(parent);
    REQUIRE(!parent.Value().IsNull());
    const RootedActor body = MakeActor(save, At(1.0, 2.0, 3.0));
    Attach(world, body.root, parent.Value());
    const ComponentState before = StateOf(world, body.root);
    const PrefabInstanceId ids[] = {nested.Value()};
    const ObjectHandle roots[] = {body.actor};
    ComponentGuids guids;
    Array<PrefabSavedNode> nodes(save.scene.env.allocator);
    CheckRefused(save, SpaceInput(save, guids, roots, nodes, ids), OuterId,
                 ErrorCode::InvalidArgument, AssetDiagnosticCode::PrefabExternalReference,
                 "body attached to nested");
    CHECK(Same(StateOf(world, body.root), before));
}

// WritePrefabPackage는 칸을 채우고 dirty로 둔다. 이어서 저장하면 SavePrefab과 같은 revision이다.
TEST(PrefabSaveSpace_WriteLeavesPackageUnsaved) {
    SaveScene save("prefab-save-space-write");
    REQUIRE(save.ready);
    World& world = *save.side.world;
    const RootedActor alone = MakeActor(save, At(520.0, -180.0, 30.0));
    const ObjectHandle roots[] = {alone.actor};
    REQUIRE(world.Settle());
    ComponentGuids guids;
    Array<PrefabSavedNode> nodes(save.scene.env.allocator);
    const PrefabSaveInput input = SpaceInput(save, guids, roots, nodes);
    REQUIRE(WritePrefabPackage(save.scene.env.allocator, *save.scene.set, world, input,
                               FixedId(OuterId)));
    const EditorPackageInfo* info = save.scene.set->Find(FixedId(OuterId));
    REQUIRE(info != nullptr);
    CHECK(info->dirty);
    const Snapshot written = save.Take(OuterId);
    CHECK(written.objects == 2);
    CHECK(nodes.Size() == 2);
    REQUIRE(save.Save(input));
    CHECK(save.Take(OuterId) == written);
    CHECK(!save.scene.set->Find(FixedId(OuterId))->dirty);
}

// 구간을 겹쳐 열 수 없고, End는 두 번 불러도 된다. root가 없는 Actor는 건너뛴다.
TEST(RootTransformSaveSwap_BeginAndEnd) {
    SaveScene save("root-transform-swap");
    REQUIRE(save.ready);
    World& world = *save.side.world;
    const RootedActor alone = MakeActor(save, At(520.0, -180.0, 30.0));
    const ObjectHandle bare = save.Spawn<Actor>();
    const ObjectHandle actors[] = {alone.actor, bare};
    const ComponentState before = StateOf(world, alone.root);
    RootTransformSaveSwap swap(save.scene.env.allocator);
    REQUIRE(swap.Begin(world, actors, Pivot));
    CHECK(swap.ChangedCount() == 1);
    CHECK(
        StateOf(world, alone.root).relative.translation.Equals(Vec3d(20.0, 20.0, 0.0), Tolerance));
    CHECK(SaveErrorOf(swap.Begin(world, actors, Pivot)) == ErrorCode::InvalidArgument);
    swap.End();
    swap.End();
    CHECK(swap.ChangedCount() == 0);
    CHECK(Same(StateOf(world, alone.root), before));
}

} // namespace rocks::prefab_placement_test::save_space_file
