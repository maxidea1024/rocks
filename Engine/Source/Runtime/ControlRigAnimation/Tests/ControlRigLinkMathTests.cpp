#include "../../ControlRig/Tests/RigTestHierarchy.h"
#include "../Private/ControlRigInputWriter.h"
#include "../Private/ControlRigLinkMath.h"

#include <ControlRig/RigTransformMath.h>
#include <Platform/PlatformMath.h>

#include <Base/InitializerList.h>

// 잇기의 자리 계산과 입력 쓰기다(Docs/Design/ControlRig 12.2, 12.3절).
namespace rocks::test {
namespace control_rig_link_math_tests_file {

using namespace rig_test;
using detail::ControlRigBlendBase;
using detail::ControlRigElementInput;
using detail::ControlRigElementValue;

// 회전 90도의 위치 (10, 0, 0)은 (0, 10, 0)이 된다.
Transform3d Quarter(double x, double y, double z, double scale = 1.0) noexcept {
    return Transform3d(Rotator<double>(0.0, 90.0, 0.0).ToQuaternion(), Vec3d(x, y, z),
                       Vec3d::Splat(scale));
}

TEST(ControlRigLinkMath_OffsetIsOnTheAxesOfTheFollowedSide) {
    const Transform3d rigToWorld = Quarter(100.0, 0.0, 0.0, 2.0);
    const Transform3d offset = At(10.0, 0.0, 0.0);
    // 출력: 요소 (0, 5, 0)이 90도 돌아 있으면 offset은 rig의 +Y로 10이다.
    const Transform3d element = Quarter(0.0, 5.0, 0.0);
    CHECK(NearTransform(
        detail::ComponentPlaceFrom(element, offset, rigToWorld, ControlRigLinkSpace::Component),
        Quarter(0.0, 15.0, 0.0)));
    // rig의 (0, 15, 0)은 World에서 (100 - 30, 0, 0)이다.
    const Transform3d placed =
        detail::ComponentPlaceFrom(element, offset, rigToWorld, ControlRigLinkSpace::World);
    CHECK(NearTransform(placed, Transform3d(Rotator<double>(0.0, 180.0, 0.0).ToQuaternion(),
                                            Vec3d(70.0, 0.0, 0.0), Vec3d::Splat(2.0))));
    // 입력: 180도 돌고 크기가 2인 컴포넌트의 offset 10은 World의 -X로 20이다. rig에서는 +Y로
    // 10이다.
    CHECK(NearTransform(
        detail::ElementPlaceFrom(placed, offset, rigToWorld, ControlRigLinkSpace::World),
        Quarter(0.0, 25.0, 0.0)));
    CHECK(NearTransform(
        detail::ElementPlaceFrom(element, offset, rigToWorld, ControlRigLinkSpace::Component),
        Quarter(0.0, 15.0, 0.0)));
}

TEST(ControlRigLinkMath_InputUndoesOutput) {
    RandomStream random(72);
    for (int index = 0; index < 200; ++index) {
        const Transform3d element = RandomTransform(random);
        const Transform3d rigToWorld = RandomTransform(random);
        const Transform3d none = Transform3d::Identity();
        const Transform3d placed =
            detail::ComponentPlaceFrom(element, none, rigToWorld, ControlRigLinkSpace::World);
        CHECK(NearTransform(
            detail::ElementPlaceFrom(placed, none, rigToWorld, ControlRigLinkSpace::World),
            element));
    }
}

TEST(ControlRigLinkMath_WeightIsClamped) {
    CHECK(detail::RigLinkWeight(0.25f) == 0.25f);
    CHECK(detail::RigLinkWeight(-1.0f) == 0.0f);
    CHECK(detail::RigLinkWeight(3.0f) == 1.0f);
    CHECK(detail::RigLinkWeight(static_cast<float>(platform::PlatformMath::Infinity<double>())) ==
          1.0f);
    const float infinity = static_cast<float>(platform::PlatformMath::Infinity<double>());
    CHECK(detail::RigLinkWeight(infinity - infinity) == 0.0f);
}

TEST(ControlRigBlendBase_KeepsTheValueBeforeTheLink) {
    ControlRigBlendBase<double> base;
    CHECK(base.Take(4.0) == 4.0);
    base.Remember(7.0);
    // 자기가 쓴 값이면 바탕은 그대로다.
    CHECK(base.Take(7.0) == 4.0);
    // 남이 바꿨다.
    CHECK(base.Take(9.0) == 9.0);
}

struct WriterScene : RigScene {
    // 앞의 것이 부모인 본 둘이다.
    WriterScene() noexcept {
        root = Bone("root", NoElement, At(0.0, 0.0, 0.0));
        child = Bone("child", root, At(10.0, 0.0, 0.0));
    }

    ControlRigElementInput To(uint32 element, const Transform3d& target, float weight,
                              ControlRigBlendBase<ControlRigElementValue>& base) noexcept {
        ControlRigElementInput input;
        input.element = element;
        input.target = target;
        input.weight = weight;
        input.base = &base;
        return input;
    }

    uint32 root = 0;
    uint32 child = 0;
};

// 목록의 차례와 관계없이 둘 다 자기 목표에 있다.
TEST(ControlRigInputWriter_ParentAndChildReachTheirTargets) {
    for (const bool childFirst : {false, true}) {
        WriterScene scene;
        ControlRigBlendBase<ControlRigElementValue> bases[2];
        ControlRigElementInput inputs[2];
        const Transform3d rootTarget = Quarter(5.0, 6.0, 7.0);
        const Transform3d childTarget = At(-3.0, 0.0, 1.0);
        inputs[childFirst ? 1 : 0] = scene.To(scene.root, rootTarget, 1.0f, bases[0]);
        inputs[childFirst ? 0 : 1] = scene.To(scene.child, childTarget, 1.0f, bases[1]);
        detail::WriteRigInputs(scene.hierarchy, Span<ControlRigElementInput>(inputs));
        CHECK(NearTransform(scene.Global(scene.root), rootTarget));
        CHECK(NearTransform(scene.Global(scene.child), childTarget));
    }
}

// 놓지 않은 자식은 따라가고, 가중 0은 바탕으로 되돌린다.
TEST(ControlRigInputWriter_WeightBlendsFromTheBase) {
    WriterScene scene;
    ControlRigBlendBase<ControlRigElementValue> base;
    for (int frame = 0; frame < 60; ++frame) {
        ControlRigElementInput inputs[] = {scene.To(scene.root, At(0.0, 20.0, 0.0), 0.5f, base)};
        detail::WriteRigInputs(scene.hierarchy, Span<ControlRigElementInput>(inputs));
        CHECK(NearTransform(scene.Global(scene.root), At(0.0, 10.0, 0.0)));
        CHECK(NearTransform(scene.Global(scene.child), At(10.0, 10.0, 0.0)));
    }

    ControlRigElementInput inputs[] = {scene.To(scene.root, At(0.0, 20.0, 0.0), 0.0f, base)};
    detail::WriteRigInputs(scene.hierarchy, Span<ControlRigElementInput>(inputs));
    CHECK(NearTransform(scene.Global(scene.root), At(0.0, 0.0, 0.0)));
}

// 컨트롤의 바탕은 컨트롤의 값이다. 한 바퀴를 넘은 각도가 남는다.
TEST(ControlRigInputWriter_ControlKeepsItsValueAsTheBase) {
    RigScene scene;
    const uint32 dial = scene.Control("dial", NoElement, RigControlType::Rotator);
    const RigControlValue turned = RigControlValue::FromRotator(Rotator<double>(0.0, 370.0, 0.0));
    REQUIRE(scene.hierarchy.SetControlValue(dial, turned));
    ControlRigBlendBase<ControlRigElementValue> base;
    ControlRigElementInput input;
    input.element = dial;
    input.target = Turned(0.0, 90.0, 0.0);
    input.base = &base;
    detail::WriteRigInputs(scene.hierarchy, Span<ControlRigElementInput>(&input, 1));
    CHECK(NearRotation(scene.Global(dial).rotation, Turned(0.0, 90.0, 0.0).rotation));
    input.weight = 0.0f;
    detail::WriteRigInputs(scene.hierarchy, Span<ControlRigElementInput>(&input, 1));
    CHECK(scene.hierarchy.ControlValue(dial) == turned);
}

TEST(ControlRigInputWriter_RefusesAnUnusableTarget) {
    WriterScene scene;
    ControlRigBlendBase<ControlRigElementValue> bases[2];
    ControlRigElementInput inputs[] = {
        scene.To(scene.root, At(platform::PlatformMath::Infinity<double>(), 0.0, 0.0), 1.0f,
                 bases[0]),
        scene.To(scene.child, At(1.0, 2.0, 3.0), 1.0f, bases[1])};
    detail::WriteRigInputs(scene.hierarchy, Span<ControlRigElementInput>(inputs));
    CHECK((inputs[0].isRefused && !inputs[1].isRefused));
    CHECK(NearTransform(scene.Global(scene.root), At(0.0, 0.0, 0.0)));
    CHECK(NearTransform(scene.Global(scene.child), At(1.0, 2.0, 3.0)));
}

} // namespace control_rig_link_math_tests_file
} // namespace rocks::test
