#pragma once

#include <Base/Types.h>
#include <ControlRig/RigNodeContext.h>
#include <Core/Math/Color.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>

namespace rocks::rig_nodes {

// 디버그 노드가 그릴 선을 스택에 모아 RigDebugOutput에 보낸다(Docs/Design/ControlRig 9.11절).
// 자리가 차거나 사라질 때 보낸다. 할당하지 않는다.
//
// 사용 예:
//   RigDebugLines lines(context, color, thickness, space);
//   lines.Add(start, end);
class RigDebugLines {
public:
    static constexpr uint32 MaxPoints = 64;

    // context의 Debug()가 있어야 한다. space는 점이 놓인 자리다.
    RigDebugLines(RigNodeContext& context, const LinearColor& color, double thickness,
                  const Transform3d& space) noexcept
        : context_(context), space_(space), color_(color), thickness_(thickness) {
    }

    ~RigDebugLines() noexcept {
        Send();
    }

    RigDebugLines(const RigDebugLines&) = delete;
    RigDebugLines& operator=(const RigDebugLines&) = delete;

    // 끝이 유한하지 않은 선은 그리지 않고 NotFinite를 알린다.
    void Add(const Vec3d& from, const Vec3d& to) noexcept;

private:
    void Send() noexcept;

    RigNodeContext& context_;
    Transform3d space_;
    LinearColor color_;
    double thickness_;
    uint32 count_ = 0;
    Vec3d points_[MaxPoints];
};

} // namespace rocks::rig_nodes
