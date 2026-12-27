#pragma once

#include <Core/Math/Transform.h>
#include <Meta/Annotations.h>
#include <World/Component.h>
#include <World/Movement/IRootMotionModifier.h>
#include <World/Movement/RootMotionModifierContext.h>

namespace rocks::world_fixture {

// 받은 움직임을 기록하고 정한 만큼 바꾸는 root motion 수정자다(Docs/Design/MotionWarping 4.7절).
ROCKS_CLASS()
class RootMotionModifierFixture final : public Component, public IRootMotionModifier {
    ROCKS_GENERATED_BODY()

public:
    using Hook = void (*)(void* user) noexcept;

    explicit RootMotionModifierFixture(Allocator& allocator) noexcept : Component(allocator) {
    }

    Transform3f ModifyRootMotion(const RootMotionModifierContext& context,
                                 const Transform3f& motion) noexcept override {
        ++calls;
        lastContext = context;
        lastMotion = motion;
        Transform3f modified = motion;
        modified.translation = motion.translation + added;
        modified.rotation = turn * motion.rotation;
        if (hook != nullptr) {
            hook(hookUser);
        }

        return modified;
    }

    // 움직임에 더하는 이동(component 공간)과 회전이다.
    ROCKS_NATIVE() Vec3 added;
    ROCKS_NATIVE() Quat turn = Quat::Identity();
    // 움직임을 고칠 때마다 부른다(게임의 처리기 자리).
    ROCKS_NATIVE() Hook hook = nullptr;
    ROCKS_NATIVE() void* hookUser = nullptr;
    ROCKS_NATIVE() uint32 calls = 0;
    ROCKS_NATIVE() RootMotionModifierContext lastContext;
    ROCKS_NATIVE() Transform3f lastMotion = Transform3f::Identity();
};

} // namespace rocks::world_fixture
