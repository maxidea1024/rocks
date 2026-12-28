#include "RigTestHierarchy.h"

#include <TestSupport/NFailAllocator.h>

// 노드가 쓰는 계층의 함수를 시험한다: 컨트롤을 놓기, 부모의 차례, 부모를 한꺼번에 바꾸기
// (Docs/Design/ControlRig 9.3, 9.5절).
using namespace rocks;
using namespace rocks::rig_test;

namespace {

constexpr RigPoseKind Poses[] = {RigPoseKind::Initial, RigPoseKind::Current};

// 부모 하나나 둘을 따르는 피벗과 컨트롤이 섞인 계층이다.
struct PlaceScene : RigScene {
    static constexpr uint32 Count = 16;

    explicit PlaceScene(RandomStream& random) noexcept {
        for (uint32 index = 0; index < Count; ++index) {
            const uint32 parent = index == 0 ? NoElement : random.NextUInt32Below(index);
            const Name name = Numbered("e", index);
            const auto added = index % 2 == 0
                                   ? builder.AddPivot(name, parent, RandomTransform(random))
                                   : builder.AddControl(name, parent, RigControlSettings(),
                                                        RandomTransform(random));
            CHECK(added && added.Value() == index);
            if (index > 2 && index % 3 == 0) {
                const uint32 other = random.NextUInt32Below(index);
                CHECK(other == parent ||
                      builder.AddParent(index, other, RigParentWeight(random.NextDouble01())));
            }
        }
    }
};

// 따르는 부모는 자식보다 작고, 차례는 0부터 하나씩이다.
bool AreRanksRight(const RigHierarchy& rig, RigPoseKind pose) noexcept {
    bool isUsed[PlaceScene::Count + 1] = {};
    for (uint32 element = 0; element < rig.ElementCount(); ++element) {
        const uint32 rank = rig.ParentRank(element, pose);
        if (rank >= rig.ElementCount() || isUsed[rank]) {
            return false;
        }

        isUsed[rank] = true;
        for (uint32 index = 0; index < rig.ParentCount(element); ++index) {
            if (rig.ParentWeight(element, index, pose).AffectsAny() &&
                rig.ParentRank(rig.Parent(element, index), pose) >= rank) {
                return false;
            }
        }
    }

    return true;
}

} // namespace

// 값은 그대로 두고 놓인 자리만 바꾼다.
TEST(RigHierarchyPlace_ControlsGoWhereTheyArePut) {
    RandomStream random(31);
    for (uint32 round = 0; round < 40; ++round) {
        PlaceScene scene(random);
        RigHierarchy& rig = scene.hierarchy;
        for (uint32 control = 1; control < PlaceScene::Count; control += 2) {
            const RigPoseKind pose = Poses[random.NextUInt32Below(2)];
            Transform3d value = RandomTransform(random);
            value.scale = value.scale * (round % 4 == 0 ? -1.0 : 1.0);
            CHECK(rig.SetTransform(control, value, RigSpace::Local, pose));
            const RigControlValue before = rig.ControlValue(control, pose);
            const RigSpace space = round % 2 == 0 ? RigSpace::Local : RigSpace::Global;
            const Transform3d target = RandomTransform(random);
            CHECK(rig.PlaceControl(control, target, space, pose));
            CHECK(rig.ControlValue(control, pose) == before);
            CHECK(NearTransform(space == RigSpace::Local
                                    ? rig.PlacedLocal(control, pose)
                                    : rig.Transform(control, RigSpace::Global, pose),
                                target, 1.0e-5));
        }
    }
}

// 값의 크기가 0인 축은 어떤 오프셋으로도 되돌릴 수 없으므로 앞 오프셋의 것을 쓴다.
TEST(RigHierarchyPlace_ZeroScaleKeepsTheOldOffset) {
    RigScene scene;
    const uint32 control = scene.Control("c", NoElement, RigControlType::Transform);
    Transform3d offset = At(1.0, 0.0, 0.0);
    offset.scale = Vec3d(2.0, 3.0, 4.0);
    CHECK(scene.hierarchy.SetControlOffset(control, offset));
    Transform3d value = At(0.0, 0.0, 0.0);
    value.scale = Vec3d(0.0, 1.0, -1.0);
    CHECK(scene.hierarchy.SetTransform(control, value, RigSpace::Local));
    Transform3d target = Turned(0.0, 90.0, 0.0, 6.0);
    target.scale = Vec3d(5.0, 6.0, 7.0);
    CHECK(scene.hierarchy.PlaceControl(control, target, RigSpace::Local));
    const Transform3d found = scene.hierarchy.ControlOffset(control);
    CHECK((found.scale - Vec3d(2.0, 6.0, -7.0)).Length() < 1.0e-9);
    const Transform3d placed = scene.hierarchy.PlacedLocal(control);
    CHECK((placed.translation - target.translation).Length() < 1.0e-9 &&
          NearRotation(placed.rotation, target.rotation));

    // 쓸 수 없는 것은 바꾸지 않는다.
    target.translation.x = __builtin_nan("");
    CHECK(!scene.hierarchy.PlaceControl(control, target, RigSpace::Local));
    CHECK(NearTransform(scene.hierarchy.PlacedLocal(control), placed));
}

TEST(RigHierarchyPlace_RanksFollowEveryChange) {
    RandomStream random(5150);
    for (uint32 round = 0; round < 40; ++round) {
        PlaceScene scene(random);
        RigHierarchy& rig = scene.hierarchy;
        CHECK(AreRanksRight(rig, RigPoseKind::Initial) && AreRanksRight(rig, RigPoseKind::Current));
        for (uint32 step = 0; step < 30; ++step) {
            const uint32 count = rig.ElementCount();
            const uint32 element = random.NextUInt32Below(count);
            const uint32 other = random.NextUInt32Below(count);
            const RigPoseKind pose = Poses[random.NextUInt32Below(2)];
            switch (random.NextUInt32Below(7)) {
            case 0:
                (void)rig.SwitchParent(element, other, RigParentChange::KeepGlobal, pose);
                break;
            case 1: {
                const uint32 parents[] = {other, random.NextUInt32Below(count)};
                const RigParentWeight weights[] = {RigParentWeight(1.0),
                                                   RigParentWeight(random.NextDouble01())};
                (void)rig.SetParents(element, parents, weights, RigParentChange::KeepLocal, pose);
                break;
            }
            case 2:
                rig.ResetToInitial();
                break;
            case 3:
                rig.StoreAsInitial();
                break;
            case 4:
                (void)rig.ResetToInitial(RigElementKind::Pivot);
                break;
            case 5:
                if (count > 4) {
                    scene.builder.Remove(element);
                }

                break;
            default: {
                RigHierarchy copy(scene.allocator);
                CHECK(copy.CopyFrom(rig));
                CHECK(AreRanksRight(copy, RigPoseKind::Current));
                rig = Move(copy);
                break;
            }
            }

            const bool areRight = AreRanksRight(rig, RigPoseKind::Initial) &&
                                  AreRanksRight(rig, RigPoseKind::Current);
            CHECK(areRight);
            if (!areRight) {
                return;
            }
        }
    }
}

TEST(RigHierarchyPlace_SetParentsReplacesTheWeights) {
    RigScene scene;
    const uint32 a = scene.Bone("a", NoElement, At(10.0, 0.0, 0.0));
    const uint32 b = scene.Bone("b", NoElement, At(0.0, 10.0, 0.0));
    const uint32 child = scene.Pivot("child", a, At(1.0, 0.0, 0.0));
    const uint32 below = scene.Pivot("below", child, At(1.0, 0.0, 0.0));
    RigHierarchy& rig = scene.hierarchy;
    const auto set = [&](Span<const uint32> parents, Span<const RigParentWeight> weights,
                         RigParentChange change = RigParentChange::KeepGlobal) noexcept {
        return rig.SetParents(child, parents, weights, change).Error();
    };
    const RigParentWeight ones[] = {RigParentWeight(1.0), RigParentWeight(1.0),
                                    RigParentWeight(4.0)};
    const auto isUnchanged = [&]() noexcept {
        return rig.ParentCount(child) == 1 && rig.ParentWeight(child, 0) == RigParentWeight(1.0) &&
               NearTransform(scene.Global(child), At(11.0, 0.0, 0.0));
    };

    // 하나라도 틀리면 아무것도 바꾸지 않는다.
    const uint32 cycle[] = {b, below};
    const uint32 self[] = {b, child};
    CHECK(set(cycle, Span<const RigParentWeight>(ones, 2)) == ErrorCode::CycleDetected &&
          isUnchanged());
    CHECK(set(self, Span<const RigParentWeight>(ones, 2)) == ErrorCode::CycleDetected &&
          isUnchanged());
    const RigParentWeight unfollowed[] = {RigParentWeight(1.0), RigParentWeight(0.0)};
    CHECK(set(self, unfollowed) == ErrorCode::CycleDetected && isUnchanged());
    CHECK(set(cycle, Span<const RigParentWeight>(ones, 1)) == ErrorCode::InvalidArgument &&
          isUnchanged());
    const RigParentWeight bad[] = {RigParentWeight(1.0), RigParentWeight(__builtin_nan(""))};
    const uint32 both[] = {b, a};
    CHECK(set(both, bad) == ErrorCode::InvalidArgument && isUnchanged());
    CHECK(rig.SetParents(a, both, Span<const RigParentWeight>(ones, 2)).Error() ==
          ErrorCode::InvalidArgument);

    // 가중이 0이면 아래의 요소도 목록에 들 수 있다.
    CHECK(rig.SetParents(child, cycle, unfollowed, RigParentChange::KeepLocal));
    CHECK(rig.ParentCount(child) == 3 && rig.FirstParent(child) == b);
    CHECK(NearTransform(scene.Global(child), At(1.0, 10.0, 0.0)));

    // 같은 부모는 뒤의 것이다.
    const uint32 twice[] = {a, b, a};
    CHECK(rig.SetParents(child, twice, ones, RigParentChange::KeepLocal));
    CHECK(rig.ParentWeight(child, 0) == RigParentWeight(4.0) && rig.ParentCount(child) == 3);
    CHECK(NearTransform(scene.Global(child), At(9.0, 2.0, 0.0)));

    // 빈 목록은 원점이다. 자리는 그대로다.
    CHECK(rig.SetParents(child, Span<const uint32>(), Span<const RigParentWeight>()));
    CHECK(rig.FirstParent(child) == NoElement &&
          NearTransform(scene.Global(child), At(9.0, 2.0, 0.0)));
}

TEST(RigHierarchyPlace_SetParentsFailsWhole) {
    RigScene names;
    for (uint64 attempt = 1;; ++attempt) {
        SystemAllocator system;
        test::NFailAllocator allocator(system);
        RigHierarchy rig(allocator);
        RigHierarchyBuilder builder(rig);
        const auto first = builder.AddBone(names.Text("a"), NoElement, At(10.0, 0.0, 0.0));
        REQUIRE(first);
        const auto child = builder.AddPivot(names.Text("c"), first.Value(), At(1.0, 0.0, 0.0));
        REQUIRE(child);
        uint32 parents[40];
        RigParentWeight weights[40];
        for (uint32 index = 0; index < 40; ++index) {
            const auto added =
                builder.AddBone(names.Numbered("b", index), NoElement, At(0.0, 0.0, 0.0));
            REQUIRE(added);
            parents[index] = added.Value();
        }

        allocator.FailOnAttempt(attempt);
        const auto changed = rig.SetParents(child.Value(), parents, weights);
        allocator.DisableFailure();
        if (changed) {
            CHECK(attempt > 1 && rig.ParentCount(child.Value()) == 41);
            break;
        }

        CHECK(changed.Error() == ErrorCode::OutOfMemory && rig.ParentCount(child.Value()) == 1 &&
              rig.FirstParent(child.Value()) == first.Value());
    }
}
