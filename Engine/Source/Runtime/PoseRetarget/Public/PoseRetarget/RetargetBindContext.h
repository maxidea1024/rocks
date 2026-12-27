#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <PoseRetarget/RetargetBindIssue.h>
#include <PoseRetarget/RetargetChainPair.h>
#include <PoseRetarget/RetargetSide.h>
#include <PoseRetarget/RetargetSkeleton.h>

namespace rocks {

// step을 메시 짝에 연결할 때 보는 것이다. 두 뼈대는 연결한 step보다 오래 살므로 step이 가리켜도
// 된다.
class ROCKS_POSERETARGET_API RetargetBindContext {
public:
    RetargetBindContext(const RetargetSkeleton& source, const RetargetSkeleton& target,
                        Span<const RetargetChainPair> pairs, uint32 step,
                        Array<RetargetBindIssue>& issues) noexcept
        : source_(source), target_(target), pairs_(pairs), step_(step), issues_(issues) {
    }

    const RetargetSkeleton& Source() const noexcept {
        return source_;
    }

    const RetargetSkeleton& Target() const noexcept {
        return target_;
    }

    // 짝지은 사슬이다. 도는 차례다(2.3절).
    Span<const RetargetChainPair> ChainPairs() const noexcept {
        return pairs_;
    }

    // 쓰지 못한 것을 적는다. 메모리가 모자라면 Finish가 알린다.
    void Report(RetargetBindIssue::Kind kind, Name name = {},
                RetargetSide side = RetargetSide::Target) noexcept;

    // 본을 찾는다. 없으면 까닭을 적고 −1을 준다. 대상에서는 가상 본도 쓰지 못한다.
    int32 FindBone(Name name, RetargetSide side) noexcept;

    // 원본의 자리를 대상의 크기로 바꾸는 비율을 정한다(3.1절). 모든 step이 RetargetFrame에서 본다.
    // 여러 번 정하면 마지막 것이다. 쉬는 step이 정한 것은 쓰지 않는다.
    void SetPelvisScale(const Vec3d& scale) noexcept {
        pelvisScale_ = scale;
    }

    const Optional<Vec3d>& PelvisScale() const noexcept {
        return pelvisScale_;
    }

    // 오류: Report가 적지 못했으면 OutOfMemory.
    Result<void> Finish() const noexcept {
        return isOutOfMemory_ ? Result<void>::Failure(ErrorCode::OutOfMemory)
                              : Result<void>::Success();
    }

private:
    const RetargetSkeleton& source_;
    const RetargetSkeleton& target_;
    Span<const RetargetChainPair> pairs_;
    uint32 step_;
    Array<RetargetBindIssue>& issues_;
    Optional<Vec3d> pelvisScale_;
    bool isOutOfMemory_ = false;
};

} // namespace rocks
