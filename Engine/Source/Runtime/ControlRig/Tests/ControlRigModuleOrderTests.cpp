#include <Base/InitializerList.h>
#include <ControlRig/ControlRigModuleOrder.h>
#include <ControlRig/RigHierarchy.h>
#include <ControlRig/RigTransformMath.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

// 모듈의 차례와 이름, 거울에 비추는 계산의 시험이다(Docs/Design/ControlRig 18.5·18.10절).
namespace control_rig_module_order_tests_file {

using namespace rocks;

constexpr uint32 NoModule = RigHierarchy::NoModule;

bool IsSame(const Array<uint32>& found, std::initializer_list<uint32> expected) noexcept {
    bool isSame = found.Size() == expected.size();
    usize index = 0;
    for (const uint32 entry : expected) {
        isSame = isSame && found[index++] == entry;
    }

    return isSame;
}

TEST(ControlRigModuleOrder_ParentsComeFirst) {
    SystemAllocator allocator;
    Array<uint32> order(allocator);
    Array<uint32> cycles(allocator);
    uint32 parents[] = {2, NoModule, 1, 1, 2, NoModule};
    REQUIRE(OrderControlRigModules(parents, order, cycles));
    CHECK(IsSame(order, {1, 2, 0, 4, 3, 5}) && cycles.IsEmpty());
    REQUIRE(OrderControlRigModules({}, order, cycles));
    CHECK(order.IsEmpty() && cycles.IsEmpty());
}

// 도는 것에 매달린 0은 돌지 않으므로 부모가 그대로다.
TEST(ControlRigModuleOrder_BreaksCyclesOnce) {
    SystemAllocator allocator;
    Array<uint32> order(allocator);
    Array<uint32> cycles(allocator);
    uint32 parents[] = {2, 2, 1, 3, NoModule};
    REQUIRE(OrderControlRigModules(parents, order, cycles));
    CHECK(IsSame(order, {4, 1, 2, 0, 3}) && IsSame(cycles, {1, 3}));
    CHECK(parents[0] == 2 && parents[1] == NoModule && parents[2] == 1 && parents[3] == NoModule);
}

TEST(ControlRigModuleOrder_NamesStartWithTheModule) {
    CHECK(RigModuleNameOf("arm_l/hand") == StringView("arm_l"));
    CHECK(RigModuleNameOf("arm_l/hand/tip") == StringView("arm_l"));
    CHECK(RigModuleNameOf("hand").IsEmpty() && RigModuleNameOf("").IsEmpty());
    CHECK(RigModuleNameOf("/hand").IsEmpty());
}

// 비춘 회전의 축은 원래 축을 비춘 것이고, 뒤집는 축 하나만 반대다.
TEST(ControlRigModuleOrder_ReflectsAxes) {
    RandomStream random(0x10f);
    const Vec3d axes[] = {Vec3d(1.0, 0.0, 0.0), Vec3d(0.0, 1.0, 0.0), Vec3d(0.0, 0.0, 1.0)};
    for (uint32 round = 0; round < 90; ++round) {
        const uint32 mirror = round % 3;
        const uint32 flip = round / 3 % 3;
        const Quatd rotation =
            Rotator<double>(random.NextInt32InRange(-90, 90), random.NextInt32InRange(-180, 180),
                            random.NextInt32InRange(-180, 180))
                .ToQuaternion();
        const Quatd reflected = ReflectRigRotation(rotation, mirror, flip);
        for (uint32 axis = 0; axis < 3; ++axis) {
            const Vec3d expected = ReflectRigPoint(rotation.RotateVector(axes[axis]), mirror) *
                                   (axis == flip ? -1.0 : 1.0);
            CHECK((reflected.RotateVector(axes[axis]) - expected).Length() < 1.0e-12);
        }
    }
}

} // namespace control_rig_module_order_tests_file
