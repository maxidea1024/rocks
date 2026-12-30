#include "RigTestHierarchy.h"

#include <TestSupport/NFailAllocator.h>

using namespace rocks;
using namespace rocks::rig_test;
using rocks::test::NFailAllocator;

TEST(RigHierarchyBuilder_RejectsBadElements) {
    RigScene scene;
    const uint32 root = scene.Bone("root", NoElement, At(0.0, 0.0, 0.0));
    const uint32 version = scene.hierarchy.TopologyVersion();
    CHECK(scene.builder.AddBone(scene.Text("root"), NoElement, At(0.0, 0.0, 0.0)).Error() ==
          ErrorCode::AlreadyExists);
    CHECK(scene.builder.AddBone(Name(), root, At(0.0, 0.0, 0.0)).Error() ==
          ErrorCode::InvalidArgument);
    Transform3d bad;
    bad.translation.x = platform::PlatformMath::QuietNaN<double>();
    CHECK(scene.builder.AddPivot(scene.Text("bad"), root, bad).Error() ==
          ErrorCode::InvalidArgument);
    RigControlSettings settings;
    settings.limits[2].maximum = platform::PlatformMath::Infinity<double>();
    CHECK(scene.builder.AddControl(scene.Text("bad"), root, settings).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(scene.builder.AddControl(scene.Text("bad"), root, RigControlSettings(), bad).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(scene.hierarchy.ElementCount() == 1 && scene.hierarchy.TopologyVersion() == version);
}

TEST(RigHierarchyBuilder_SetsTheParent) {
    RigScene scene;
    const uint32 left = scene.Bone("left", NoElement, At(0.0, -10.0, 0.0));
    const uint32 right = scene.Bone("right", NoElement, Turned(0.0, 90.0, 0.0, 5.0));
    const uint32 tool = scene.Bone("tool", left, At(1.0, 0.0, 0.0));
    const uint32 tip = scene.Bone("tip", tool, At(1.0, 0.0, 0.0));
    const Transform3d tipGlobal = scene.Global(tip);
    REQUIRE(scene.builder.SetParent(tool, right));
    CHECK(scene.hierarchy.ParentCount(tool) == 1 && scene.hierarchy.Parent(tool, 0) == right);
    CHECK(NearTransform(scene.Global(tool), At(1.0, -10.0, 0.0)));
    CHECK(NearTransform(scene.Global(tip), tipGlobal));
    CHECK(NearTransform(scene.hierarchy.Transform(tool, RigSpace::Global, RigPoseKind::Initial),
                        At(1.0, -10.0, 0.0)));

    const Transform3d local = scene.Local(tool);
    REQUIRE(scene.builder.SetParent(tool, left, RigParentChange::KeepLocal));
    CHECK(NearTransform(scene.Local(tool), local));
    CHECK(NearTransform(scene.Global(tool),
                        Transform3d::MultiplyDiscardShear(local, scene.Global(left))));
    CHECK(scene.builder.SetParent(left, tip).Error() == ErrorCode::CycleDetected);
    CHECK(scene.builder.SetParent(left, left).Error() == ErrorCode::CycleDetected);
    REQUIRE(scene.builder.SetParent(tool, NoElement));
    CHECK(scene.hierarchy.ParentCount(tool) == 0 && scene.hierarchy.FirstParent(tool) == NoElement);
    REQUIRE(scene.builder.SetParent(left, tip));
}

TEST(RigHierarchyBuilder_ParentLists) {
    RigScene scene;
    const uint32 a = scene.Bone("a", NoElement, At(0.0, 0.0, 0.0));
    const uint32 b = scene.Bone("b", NoElement, At(10.0, 0.0, 0.0));
    const uint32 pivot = scene.Pivot("pivot", a, At(1.0, 0.0, 0.0));
    CHECK(scene.builder.AddParent(b, a).Error() == ErrorCode::InvalidArgument);
    REQUIRE(scene.builder.AddParent(pivot, b));
    CHECK(scene.builder.AddParent(pivot, b).Error() == ErrorCode::AlreadyExists);
    CHECK(scene.hierarchy.ParentCount(pivot) == 2 && scene.hierarchy.Parent(pivot, 1) == b);
    CHECK(scene.hierarchy.ParentWeight(pivot, 0) == RigParentWeight(1.0) &&
          scene.hierarchy.ParentWeight(pivot, 1) == RigParentWeight(0.0));
    CHECK(NearTransform(scene.Global(pivot), At(1.0, 0.0, 0.0)));
    REQUIRE(scene.builder.RemoveParent(pivot, a));
    CHECK(scene.hierarchy.ParentCount(pivot) == 1);
    // 따르던 부모를 뺐다. 제자리에 남고, 가중이 0인 b는 따르지 않는다.
    CHECK(NearTransform(scene.Global(pivot), At(1.0, 0.0, 0.0)));
    CHECK(scene.builder.RemoveParent(pivot, a).Error() == ErrorCode::NotFound);
    CHECK(scene.builder
              .AddParent(pivot, a, RigParentWeight(platform::PlatformMath::QuietNaN<double>()))
              .Error() == ErrorCode::InvalidArgument);
}

// 손과 칼이 서로를 부모 목록에 두고 하나씩만 따를 수 있다. 함께 따르는 것은 순환이다.
TEST(RigHierarchyBuilder_InactiveParentsMakeNoCycle) {
    RigScene scene;
    const uint32 hand = scene.Pivot("hand", NoElement, At(1.0, 0.0, 0.0));
    const uint32 sword = scene.Pivot("sword", hand, At(5.0, 0.0, 0.0));
    CHECK(scene.builder.AddParent(hand, sword, RigParentWeight(1.0)).Error() ==
          ErrorCode::CycleDetected);
    REQUIRE(scene.builder.AddParent(hand, sword));
    CHECK(scene.hierarchy.SwitchParent(hand, sword).Error() == ErrorCode::CycleDetected);
    CHECK(scene.hierarchy.SetParentWeight(hand, sword, RigParentWeight(0.0, 0.5, 0.0)).Error() ==
          ErrorCode::CycleDetected);
    REQUIRE(scene.hierarchy.SwitchParent(sword, NoElement));
    REQUIRE(scene.hierarchy.SwitchParent(hand, sword));
    CHECK(scene.hierarchy.DependsOn(hand, sword) && !scene.hierarchy.DependsOn(sword, hand));
    // Initial의 가중은 그대로다.
    CHECK(scene.hierarchy.DependsOn(sword, hand, RigPoseKind::Initial));
    CHECK(NearTransform(scene.Global(hand), At(1.0, 0.0, 0.0)) &&
          NearTransform(scene.Global(sword), At(6.0, 0.0, 0.0)));
}

TEST(RigHierarchyBuilder_RemovesElements) {
    RigScene scene;
    const uint32 root = scene.Bone("root", NoElement, At(0.0, 0.0, 10.0));
    const uint32 first = scene.Control("first", root, RigControlType::Float);
    const uint32 middle = scene.Bone("middle", root, At(5.0, 0.0, 0.0));
    const uint32 second = scene.Control("second", middle, RigControlType::Float, At(0.0, 1.0, 0.0));
    REQUIRE(scene.builder.AddParent(second, root, RigParentWeight(1.0)));
    REQUIRE(scene.hierarchy.SetControlValue(second, RigControlValue::FromFloat(4.0)));
    const Transform3d before = scene.Global(second);
    const uint32 version = scene.hierarchy.TopologyVersion();

    scene.builder.Remove(first);
    CHECK(scene.hierarchy.TopologyVersion() != version);
    CHECK(scene.hierarchy.ElementCount() == 3);
    CHECK(scene.hierarchy.Find({RigElementKind::Control, scene.Text("first")}) == NoElement);
    CHECK(scene.hierarchy.Find({RigElementKind::Control, scene.Text("second")}) == second - 1);
    CHECK(scene.hierarchy.ControlValue(second - 1).AsFloat() == 4.0);
    CHECK(NearTransform(scene.Global(second - 1), before));

    // 따르던 부모를 빼면 제자리에 남고 다른 부모는 계속 따른다.
    scene.builder.Remove(middle - 1);
    const uint32 control = second - 2;
    CHECK(scene.hierarchy.ParentCount(control) == 1 && scene.hierarchy.Parent(control, 0) == root);
    CHECK(NearTransform(scene.Global(control), before));
    REQUIRE(scene.hierarchy.SetTransform(root, At(0.0, 0.0, 20.0), RigSpace::Local));
    CHECK(math::Abs(scene.Global(control).translation.z - before.translation.z - 10.0) < 1.0e-9);

    // 같은 이름을 다시 쓸 수 있다.
    CHECK(scene.Control("first", root, RigControlType::Bool) == 2);
    scene.builder.Clear();
    CHECK(scene.hierarchy.ElementCount() == 0);
    CHECK(scene.hierarchy.Find({RigElementKind::Bone, scene.Text("root")}) == NoElement);
    CHECK(scene.Bone("root", NoElement, At(0.0, 0.0, 0.0)) == 0);
}

TEST(RigHierarchyBuilder_Renames) {
    RigScene scene;
    const uint32 a = scene.Bone("a", NoElement, At(0.0, 0.0, 0.0));
    const uint32 b = scene.Bone("b", a, At(0.0, 0.0, 0.0));
    CHECK(scene.builder.Rename(b, scene.Text("a")).Error() == ErrorCode::AlreadyExists);
    CHECK(scene.builder.Rename(b, Name()).Error() == ErrorCode::InvalidArgument);
    REQUIRE(scene.builder.Rename(b, scene.Text("b")));
    REQUIRE(scene.builder.Rename(b, scene.Text("c")));
    CHECK(scene.hierarchy.Find({RigElementKind::Bone, scene.Text("c")}) == b);
    CHECK(scene.hierarchy.Find({RigElementKind::Bone, scene.Text("b")}) == NoElement);
    CHECK(scene.hierarchy.FirstParent(b) == a);
}

TEST(RigHierarchyBuilder_LimitsTheParents) {
    RigScene scene;
    const uint32 pivot = scene.Pivot("pivot", NoElement, At(0.0, 0.0, 0.0));
    uint32 last = NoElement;
    for (uint32 index = 0; index <= RigHierarchy::MaxParents; ++index) {
        const Name name = scene.Numbered("p", index);
        last = scene.Bone(name, NoElement, At(0.0, 0.0, 0.0));
        if (index < RigHierarchy::MaxParents) {
            REQUIRE(scene.builder.AddParent(pivot, last));
        }
    }

    CHECK(scene.builder.AddParent(pivot, last).Error() == ErrorCode::CapacityExceeded);
    CHECK(scene.hierarchy.SwitchParent(pivot, last).Error() == ErrorCode::CapacityExceeded);
    CHECK(scene.hierarchy.ParentCount(pivot) == RigHierarchy::MaxParents);
}

// 어느 할당이 실패해도 바뀐 것이 없다.
TEST(RigHierarchyBuilder_FailedChangesLeaveNothing) {
    RigScene scene;
    const Name names[] = {scene.Text("a"), scene.Text("b"), scene.Text("c"), scene.Text("d")};
    bool succeeded = false;
    uint32 failures = 0;
    for (uint64 attempt = 1; attempt < 64 && !succeeded; ++attempt) {
        NFailAllocator limited(scene.allocator);
        RigHierarchy hierarchy(limited);
        RigHierarchyBuilder builder(hierarchy);
        limited.FailOnAttempt(attempt);
        succeeded = true;
        const auto keep = [&](const auto& result, uint32 count, uint32 version) noexcept {
            if (!result) {
                CHECK(result.Error() == ErrorCode::OutOfMemory);
                CHECK(hierarchy.ElementCount() == count && hierarchy.TopologyVersion() == version);
                succeeded = false;
                ++failures;
            }
        };
        uint32 version = hierarchy.TopologyVersion();
        auto bone = builder.AddBone(names[0], NoElement, At(1.0, 0.0, 0.0));
        keep(bone, 0, version);
        if (!succeeded) {
            CHECK(hierarchy.Find({RigElementKind::Bone, names[0]}) == NoElement);
            continue;
        }

        version = hierarchy.TopologyVersion();
        keep(builder.AddControl(names[1], bone.Value(), RigControlSettings()), 1, version);
        if (!succeeded) {
            CHECK(hierarchy.Find({RigElementKind::Control, names[1]}) == NoElement);
            continue;
        }

        version = hierarchy.TopologyVersion();
        keep(builder.AddCurve(names[2]), 2, version);
        if (!succeeded) {
            continue;
        }

        version = hierarchy.TopologyVersion();
        keep(builder.Rename(0, names[3]), 3, version);
        CHECK(hierarchy.Find({RigElementKind::Bone, names[succeeded ? 3 : 0]}) == 0);
    }

    CHECK(succeeded && failures > 4);
}

TEST(RigHierarchyBuilder_FailedParentChangesLeaveNothing) {
    SystemAllocator system;
    uint32 failures = 0;
    for (uint32 action = 0; action < 4; ++action) {
        bool succeeded = false;
        for (uint64 attempt = 1; attempt < 16 && !succeeded; ++attempt) {
            RigScene names;
            NFailAllocator limited(system);
            RigHierarchy hierarchy(limited);
            RigHierarchyBuilder builder(hierarchy);
            // 링크의 용량이 꽉 찬 때를 지나도록 요소의 수를 늘려 간다.
            const uint32 count = static_cast<uint32>(attempt) + 2;
            for (uint32 element = 0; element < count; ++element) {
                REQUIRE(builder.AddPivot(names.Numbered("p", element), element == 0 ? NoElement : 0,
                                         At(1.0 * element, 0.0, 0.0)));
            }

            // 태그는 처음에 언제나 할당한다.
            limited.FailOnAttempt(action == 3 ? attempt : 1);
            const uint32 last = count - 1;
            const uint32 version = hierarchy.TopologyVersion();
            const Result<void> result = action == 0
                                            ? builder.AddParent(last, 1, RigParentWeight(1.0))
                                        : action == 1 ? builder.SetParent(last, 1)
                                        : action == 2 ? hierarchy.SwitchParent(last, 1)
                                                      : hierarchy.AddTag(last, names.Text("tag"));
            limited.DisableFailure();
            succeeded = result.IsOk();
            if (!succeeded) {
                ++failures;
                CHECK(result.Error() == ErrorCode::OutOfMemory);
                CHECK(hierarchy.TopologyVersion() == version);
                CHECK(hierarchy.ParentCount(last) == 1 && hierarchy.FirstParent(last) == 0);
                CHECK(!hierarchy.HasTag(last, names.Text("tag")));
            }
        }

        CHECK(succeeded);
    }

    CHECK(failures > 0);
}

TEST(RigHierarchyBuilder_LimitsTheElements) {
    RigScene scene;
    for (uint32 element = 0; element < RigHierarchy::MaxElements; ++element) {
        const Name name = scene.Numbered("e", element);
        REQUIRE(scene.builder.AddBone(name, NoElement, At(0.0, 0.0, 0.0)));
    }

    CHECK(scene.builder.AddCurve(scene.Numbered("e", 0)).Error() == ErrorCode::CapacityExceeded);
    CHECK(scene.hierarchy.ElementCount() == RigHierarchy::MaxElements);
}
