#pragma once

#include <Base/Types.h>
#include <ControlRig/RigNodeContext.h>
#include <ControlRig/RigRotationMix.h>
#include <ControlRig/RigValueView.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>

// 가중을 준 부모 여럿을 읽고 섞는다(Docs/Design/ControlRig 13.4절).
namespace rocks::rig_nodes {

struct RigConstraintParent {
    uint32 element = 0;
    double weight = 0.0;
};

// Parents와 Weights 핀이다. Weights가 비어 있으면 모두 1이다. 가중의 합은 1이고, 몫이 아주 작은
// 부모는 없다. child를 따르는 부모와 틀린 부모는 알리고 뺀다. child가 NoElement면 보지 않는다. 쓸
// 부모가 없거나 오류를 알렸으면 비어 있다.
//
// 결과는 context의 Scratch에 있다.
Span<const RigConstraintParent> ReadConstraintParents(RigNodeContext& context, uint32 child,
                                                      const RigValueView& parents,
                                                      const RigValueView& weights) noexcept;

// 회전 여럿을 하나씩 더해 섞는다. 가중의 합은 1이어야 한다.
class RigRotationBlend {
public:
    explicit RigRotationBlend(RigRotationMix mix) noexcept : mix_(mix) {
    }

    void Add(const Quatd& rotation, double weight) noexcept;

    Quatd Mixed() const noexcept;

private:
    RigRotationMix mix_;
    // Average면 성분의 합이고 아니면 지금까지 섞은 회전이다.
    Quatd mixed_ = Quatd(0.0, 0.0, 0.0, 0.0);
    double weight_ = 0.0;
};

// 크기 여럿을 섞는다. 부호는 첫 크기의 것이고 절댓값을 섞는다. 0의 부호는 양이다.
class RigScaleBlend {
public:
    // isProduct면 가중 거듭제곱의 곱이고 아니면 가중 평균이다. 곱에서는 0에 가까운 크기를 작은 수로
    // 본다. 가중이 작은 0 하나가 결과를 0으로 만들지 않는다.
    explicit RigScaleBlend(bool isProduct) noexcept
        : mixed_(isProduct ? Vec3d(1.0, 1.0, 1.0) : Vec3d()), isProduct_(isProduct) {
    }

    void Add(const Vec3d& scale, double weight) noexcept;

    Vec3d Mixed() const noexcept {
        return Vec3d(mixed_.x * signs_.x, mixed_.y * signs_.y, mixed_.z * signs_.z);
    }

private:
    Vec3d mixed_;
    Vec3d signs_ = Vec3d(1.0, 1.0, 1.0);
    bool isProduct_;
    bool isEmpty_ = true;
};

// 0에 가까운 축을 부호를 지킨 작은 수로 바꾼다. 나눌 때 쓴다.
Vec3d SafeScale(const Vec3d& scale) noexcept;

// start는 자식이 처음 있던 global이다. 부모마다 Initial에서 본 start의 자리를 지금 부모에 붙이고
// 섞은 global이다. keepsOffset이 거짓이면 부모의 자리 그대로를 섞는다. parents는 비어 있지 않아야
// 한다.
Transform3d MixParents(const RigHierarchy& hierarchy, Span<const RigConstraintParent> parents,
                       const Transform3d& start, bool keepsOffset, RigRotationMix mix) noexcept;

} // namespace rocks::rig_nodes
