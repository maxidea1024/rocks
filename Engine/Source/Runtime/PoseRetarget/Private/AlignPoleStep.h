#pragma once

#include "StepChainBinding.h"

#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <PoseRetarget/AlignPoleStepSettings.h>
#include <PoseRetarget/RetargetStep.h>

namespace rocks {

// 사슬을 시작에서 끝으로 그은 선 둘레로 돌려, 무릎과 팔꿈치가 원본과 같은 쪽을 보게 한다
// (Docs/Design/PoseRetarget 4.3절 — UE FIKRetargetAlignPoleVectorOp).
class ROCKS_POSERETARGET_API AlignPoleStep final : public RetargetStep {
public:
    // settings를 복사한 step이다. 오류: OutOfMemory.
    static Result<UniquePtr<RetargetStep>> Make(const AlignPoleStepSettings& settings,
                                                Allocator& allocator) noexcept;

    explicit AlignPoleStep(Allocator& allocator) noexcept
        : settings_(allocator), chains_(allocator), poles_(allocator) {
    }

    Result<UniquePtr<RetargetStep>> CloneUnbound(Allocator& allocator) const noexcept override;
    Result<bool> Bind(RetargetBindContext& context) noexcept override;
    Result<UniquePtr<RetargetStepWork>> CreateWork(Allocator& allocator) const noexcept override;
    Result<UniquePtr<RetargetDrivenSettings>>
    CreateDrivenSettings(Allocator& allocator) const noexcept override;
    bool Run(RetargetFrame& frame, RetargetStepWork& work) const noexcept override;

private:
    // 사슬 하나의 시작 본과 끝 본의 자리와, 시작 본의 회전이다.
    struct Line {
        Line(const Transform3d& start, const Transform3d& end) noexcept
            : rotation(start.rotation), span(end.translation - start.translation) {
        }

        Quatd rotation;
        Vec3d span;
    };

    // 리타깃 pose에서 무릎이 굽는 축을 두 시작 본에 저마다 붙여 둔 단위 벡터다. 무릎이 굽어도 이
    // 축은 움직이지 않는다.
    struct Pole {
        Vec3d source = Vec3d::Zero();
        Vec3d target = Vec3d::Zero();
        // 리타깃 pose에서 두 시작 본의 축이 어긋난 각이다(라디안).
        double restAngle = 0.0;
    };

    // 대상의 사슬 축 둘레로 대상의 극에서 원본의 극까지의 각이다(라디안). 잴 수 없으면 비어 있다.
    static Optional<double> AngleBetween(const Line& source, const Line& target,
                                         const Pole& pole) noexcept;
    // 리타깃 pose에서 사슬이 굽는 축이다. 사슬 축에 수직이고, 길이는 굽은 정도다.
    static Vec3d BendOf(const RetargetSkeleton& skeleton, const RetargetChain& chain) noexcept;
    // 리타깃 pose에서 극을 고른다. bend는 저마다의 BendOf다. 고를 수 없으면 비어 있다.
    static Optional<Pole> ChoosePole(const Line& source, const Vec3d& sourceBend,
                                     const Line& target, const Vec3d& targetBend) noexcept;

    AlignPoleStepSettings settings_;
    Array<StepChainBinding<AlignPoleSettings>> chains_;
    // chains_와 같은 차례다.
    Array<Pole> poles_;
};

} // namespace rocks
