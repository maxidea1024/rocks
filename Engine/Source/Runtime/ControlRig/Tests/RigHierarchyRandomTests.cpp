#include "RigTestHierarchy.h"

#include <Core/Math/MathUtility.h>

using namespace rocks;
using namespace rocks::rig_test;

namespace rig_hierarchy_random_tests_file {

constexpr uint32 Count = 18;

// 계층의 기억을 믿지 않고 부모들의 global에서 이 요소의 global을 구한다. 부모의 수에 따라 식을
// 나누지 않고 모두 가중 합으로 구한다. 두 회전의 Slerp만 따로 본다.
Transform3d BlendedGlobal(const RigHierarchy& hierarchy, uint32 element,
                          RigPoseKind pose) noexcept {
    Transform3d base = hierarchy.Transform(element, RigSpace::Local, pose);
    if (hierarchy.Kind(element) == RigElementKind::Control) {
        base = Transform3d::MultiplyDiscardShear(
            base, hierarchy.ControlOffset(element, RigSpace::Local, pose));
    }

    double totals[3] = {};
    for (uint32 index = 0; index < hierarchy.ParentCount(element); ++index) {
        const RigParentWeight weight = hierarchy.ParentWeight(element, index, pose);
        totals[0] += math::Max(weight.translation, 0.0);
        totals[1] += math::Max(weight.rotation, 0.0);
        totals[2] += math::Max(weight.scale, 0.0);
    }

    Vec3d translation = Vec3d::Zero();
    Vec3d scale = Vec3d::Zero();
    Quatd rotations[4];
    double shares[4] = {};
    uint32 rotationCount = 0;
    for (uint32 index = 0; index < hierarchy.ParentCount(element); ++index) {
        const RigParentWeight weight = hierarchy.ParentWeight(element, index, pose);
        const Transform3d result = Transform3d::MultiplyDiscardShear(
            base, hierarchy.Transform(hierarchy.Parent(element, index), RigSpace::Global, pose));
        if (weight.translation > 0.0) {
            translation = translation + result.translation * (weight.translation / totals[0]);
        }

        if (weight.rotation > 0.0) {
            rotations[rotationCount] = result.rotation;
            shares[rotationCount++] = weight.rotation / totals[1];
        }

        if (weight.scale > 0.0) {
            scale = scale + result.scale * (weight.scale / totals[2]);
        }
    }

    if (totals[0] > 0.0) {
        base.translation = translation;
    }

    if (totals[2] > 0.0) {
        base.scale = scale;
    }

    if (rotationCount == 1) {
        base.rotation = rotations[0];
    } else if (rotationCount == 2) {
        base.rotation = Slerp(rotations[0], rotations[1], shares[1]);
    } else if (rotationCount > 2) {
        double sums[4] = {};
        for (uint32 index = 0; index < rotationCount; ++index) {
            const Quatd& rotation = rotations[index];
            const double side = sums[0] * rotation.x + sums[1] * rotation.y + sums[2] * rotation.z +
                                sums[3] * rotation.w;
            const double share = side < 0.0 ? -shares[index] : shares[index];
            sums[0] += rotation.x * share;
            sums[1] += rotation.y * share;
            sums[2] += rotation.z * share;
            sums[3] += rotation.w * share;
        }

        const auto normalized = Quatd(sums[0], sums[1], sums[2], sums[3]).TryNormalize();
        CHECK(normalized);
        base.rotation = normalized ? normalized.Value() : Quatd::Identity();
    }

    return base;
}

// 부모 0–3개를 가진 본, 피벗, 컨트롤이 섞인 계층이다.
struct MixedScene : RigScene {
    explicit MixedScene(RandomStream& random) noexcept {
        for (uint32 element = 0; element < Count; ++element) {
            const Name name = Numbered("e", element);
            const uint32 parent = element == 0 ? NoElement : random.NextUInt32Below(element);
            const uint32 kind = element % 3;
            if (kind == 0) {
                (void)Bone(name, parent, RandomTransform(random));
                continue;
            }

            if (kind == 1) {
                CHECK(builder.AddPivot(name, parent, RandomTransform(random)));
            } else {
                RigControlSettings settings;
                settings.type = RigControlType::Transform;
                CHECK(builder.AddControl(name, parent, settings, RandomTransform(random)));
            }

            for (uint32 extra = 0; extra < 2; ++extra) {
                // 같은 부모를 다시 고르면 거절한다.
                (void)builder.AddParent(element, random.NextUInt32Below(element),
                                        RandomWeight(random));
            }
        }
    }

    static RigParentWeight RandomWeight(RandomStream& random) noexcept {
        const auto number = [&random]() noexcept {
            return random.NextBool() ? 0.0 : random.NextDouble01() + 0.05;
        };
        return RigParentWeight(number(), number(), number());
    }

    void CheckGlobals(RigPoseKind pose) noexcept {
        for (uint32 element = 0; element < Count; ++element) {
            CHECK(NearTransform(hierarchy.Transform(element, RigSpace::Global, pose),
                                BlendedGlobal(hierarchy, element, pose), 1.0e-3));
        }
    }
};

} // namespace rig_hierarchy_random_tests_file

using namespace rig_hierarchy_random_tests_file;

// 쓰기, 오프셋, 가중, 부모 바꾸기를 마구 섞는다. 가끔만 읽어서 낡은 것이 쌓이게 한다.
TEST(RigHierarchyRandom_MixedChangesStayConsistent) {
    RandomStream random(77);
    for (int32 round = 0; round < 40; ++round) {
        MixedScene scene(random);
        scene.CheckGlobals(RigPoseKind::Initial);
        scene.CheckGlobals(RigPoseKind::Current);
        for (int32 step = 0; step < 50; ++step) {
            const uint32 element = random.NextUInt32Below(Count);
            const RigPoseKind pose =
                random.NextUInt32Below(4) == 0 ? RigPoseKind::Initial : RigPoseKind::Current;
            const RigSpace space = random.NextBool() ? RigSpace::Global : RigSpace::Local;
            const RigChildMotion children =
                random.NextBool() ? RigChildMotion::Stay : RigChildMotion::Follow;
            const RigParentChange change =
                random.NextBool() ? RigParentChange::KeepGlobal : RigParentChange::KeepLocal;
            const uint32 parentCount = scene.hierarchy.ParentCount(element);
            switch (random.NextUInt32Below(5)) {
            case 0:
                if (scene.hierarchy.Kind(element) == RigElementKind::Control) {
                    CHECK(scene.hierarchy.SetControlOffset(element, RandomTransform(random), space,
                                                           pose, children));
                }

                break;
            case 1:
                if (scene.hierarchy.Kind(element) != RigElementKind::Bone && parentCount != 0) {
                    const auto changed = scene.hierarchy.SetParentWeight(
                        element,
                        scene.hierarchy.Parent(element, random.NextUInt32Below(parentCount)),
                        MixedScene::RandomWeight(random), change, pose);
                    CHECK(changed || changed.Error() == ErrorCode::CycleDetected);
                }

                break;
            case 2:
                if (scene.hierarchy.Kind(element) != RigElementKind::Bone && parentCount < 4) {
                    const auto changed = scene.hierarchy.SwitchParent(
                        element, random.NextUInt32Below(Count), change);
                    CHECK(changed || changed.Error() == ErrorCode::CycleDetected);
                }

                break;
            default: {
                // 쓴 값이 읽힌다. 함께 옮기면 다른 요소의 local이, 두고 옮기면 global이 그대로다.
                const Transform3d value = RandomTransform(random);
                const RigSpace kept =
                    children == RigChildMotion::Stay ? RigSpace::Global : RigSpace::Local;
                Transform3d before[Count];
                for (uint32 other = 0; other < Count; ++other) {
                    before[other] = scene.hierarchy.Transform(other, kept, pose);
                }

                CHECK(scene.hierarchy.SetTransform(element, value, space, pose, children));
                CHECK(
                    NearTransform(scene.hierarchy.Transform(element, space, pose), value, 1.0e-3));
                for (uint32 other = 0; other < Count; ++other) {
                    CHECK(other == element ||
                          NearTransform(scene.hierarchy.Transform(other, kept, pose), before[other],
                                        1.0e-3));
                }

                break;
            }
            }

            if (random.NextUInt32Below(6) == 0) {
                scene.CheckGlobals(pose);
            }
        }

        scene.CheckGlobals(RigPoseKind::Initial);
        scene.CheckGlobals(RigPoseKind::Current);
    }
}

// 자식이 제자리에 남는 쓰기와 global을 지키는 부모 바꾸기는 다른 요소를 움직이지 않는다.
TEST(RigHierarchyRandom_StayMovesNothingElse) {
    RandomStream random(78);
    uint32 switched = 0;
    for (int32 round = 0; round < 60; ++round) {
        MixedScene scene(random);
        Transform3d before[Count];
        for (uint32 element = 0; element < Count; ++element) {
            before[element] = scene.Global(element);
        }

        const uint32 moved = random.NextUInt32Below(Count);
        before[moved] = RandomTransform(random);
        REQUIRE(scene.hierarchy.SetTransform(moved, before[moved], RigSpace::Global,
                                             RigPoseKind::Current, RigChildMotion::Stay));
        const uint32 child = 1 + 3 * random.NextUInt32Below(Count / 3);
        const auto result = scene.hierarchy.SwitchParent(child, random.NextUInt32Below(Count));
        switched += result ? 1 : 0;
        for (uint32 element = 0; element < Count; ++element) {
            CHECK(NearTransform(scene.Global(element), before[element], 1.0e-3));
        }

        scene.CheckGlobals(RigPoseKind::Current);
    }

    CHECK(switched > 10);
}

TEST(RigHierarchyRandom_NegativeAndUnevenScale) {
    RandomStream random(79);
    for (int32 round = 0; round < 100; ++round) {
        RigScene scene;
        Transform3d parent = RandomTransform(random);
        parent.scale = parent.scale * -1.0;
        const uint32 root = scene.Bone("root", NoElement, parent);
        const uint32 child = scene.Bone("child", root, RandomTransform(random));
        const Transform3d target = RandomTransform(random);
        REQUIRE(scene.hierarchy.SetTransform(child, target, RigSpace::Global));
        const Transform3d local = scene.Local(child);
        CHECK(NearTransform(Transform3d::MultiplyDiscardShear(local, parent), target));

        // 세 축의 크기가 다르면 비틀림을 버린다. 자리는 그대로 되구한다.
        parent.scale = Vec3d(0.5, -2.0, 3.0);
        REQUIRE(scene.hierarchy.SetTransform(root, parent, RigSpace::Local) &&
                scene.hierarchy.SetTransform(child, target, RigSpace::Global));
        const Transform3d uneven = scene.Local(child);
        CHECK(uneven.IsValid());
        CHECK((Transform3d::MultiplyDiscardShear(uneven, parent).translation - target.translation)
                  .Length() < 1.0e-6);
    }
}
