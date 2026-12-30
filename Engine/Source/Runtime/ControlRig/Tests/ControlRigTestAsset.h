#pragma once

#include "RigTestProgram.h"

#include <ControlRig/ControlRig.h>
#include <ControlRig/ControlRigHierarchy.h>

namespace rocks::rig_test {

// 코드로 적는 rig 에셋 하나다.
//
//   RigAssetScene scene;
//   scene.AddElement(RigElementKind::Bone, "root");
//   scene.AddParent(scene.AddElement(RigElementKind::Bone, "hand"), RigElementKind::Bone, "root");
//   CHECK(scene.Build() == ErrorCode::None);
struct RigAssetScene : RigProgramScene {
    RigAssetScene() noexcept : rig(allocator), problems(allocator) {
    }

    // 돌려준 것은 요소의 번호다.
    uint32 AddElement(RigElementKind kind, StringView name,
                      const Transform3d& transform = Transform3d::Identity()) noexcept {
        ControlRigElement element(allocator);
        element.kind = kind;
        element.name = Text(name);
        element.transform = transform;
        CHECK(rig.elements.TryPushBack(Move(element)));
        return static_cast<uint32>(rig.elements.Size() - 1);
    }

    void AddParent(uint32 element, RigElementKind kind, StringView name,
                   const Vec3d& weight = Vec3d::One()) noexcept {
        ControlRigParent parent;
        parent.kind = kind;
        parent.name = Text(name);
        parent.weight = weight;
        CHECK(rig.elements[element].parents.TryPushBack(parent));
    }

    // 컨트롤 요소와 그 설정을 함께 더한다. 돌려준 것은 요소의 번호다.
    // 예: AddControl("reach", RigControlType::Vec2, 1.0, 2.0)
    template <typename... Numbers>
    uint32 AddControl(StringView name, RigControlType type, Numbers... value) noexcept {
        ControlRigControl control(allocator);
        control.name = Text(name);
        control.type = type;
        const double numbers[] = {0.0, static_cast<double>(value)...};
        CHECK(control.value.TryAppend(Span<const double>(numbers + 1, sizeof...(value))));
        CHECK(rig.controls.TryPushBack(Move(control)));
        return AddElement(RigElementKind::Control, name);
    }

    // 돌려준 것은 커넥터의 번호다. target이 비어 있지 않으면 혼자 돌릴 때 이을 본이다.
    uint32 AddConnector(StringView name, bool isPrimary = false, StringView target = {}) noexcept {
        ControlRigConnector connector(allocator);
        connector.name = Text(name);
        connector.isPrimary = isPrimary;
        if (!target.IsEmpty()) {
            ControlRigTarget preview;
            preview.kind = RigElementKind::Bone;
            preview.name = Text(target);
            CHECK(connector.previewTargets.TryPushBack(preview));
        }

        CHECK(rig.connectors.TryPushBack(Move(connector)));
        return static_cast<uint32>(rig.connectors.Size() - 1);
    }

    ErrorCode Build() noexcept {
        return BuildRigHierarchy(rig, built, &problems).Error();
    }

    // 잘못이 하나뿐이고 expected와 같다.
    bool HasOnly(const ControlRigProblem& expected) noexcept {
        return Build() == ErrorCode::InvalidArgument && built.ElementCount() == 0 &&
               problems.Size() == 1 && problems[0] == expected;
    }

    ControlRig rig;
    RigHierarchy built{allocator};
    Array<ControlRigProblem> problems;
};

} // namespace rocks::rig_test
