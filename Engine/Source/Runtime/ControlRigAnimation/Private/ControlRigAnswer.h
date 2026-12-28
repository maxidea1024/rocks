#pragma once

#include <AnimationRuntime/CurveSet.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks {

// 노드의 마지막 평가의 입력과 결과다(Docs/Design/ControlRig 11.8절). 같은 갱신에서 다시 물으면
// rig를 돌리지 않고 이것으로 답한다. 화면에 나간 자세와 답이 같다.
class ControlRigAnswer {
public:
    explicit ControlRigAnswer(Allocator& allocator) noexcept
        : bones_(allocator), input_(allocator), output_(allocator), inputCurves_(allocator),
          outputCurves_(allocator) {
    }

    // 본의 자리를 모두 잡는다. 오류: 할당 실패.
    Result<void> Create(uint32 boneCount) noexcept;

    void Forget() noexcept {
        isKnown_ = false;
    }

    // 평가하기 전에 입력을 적는다. place는 컴포넌트의 자리다. 오류: 할당 실패. 그때는 답이 없다.
    Result<void> KeepInput(const Transform3d& place, Span<const uint16> bones,
                           Span<const Transform3f> pose, const CurveSet& curves) noexcept;
    // 평가한 뒤에 결과를 적는다. 본은 KeepInput에 준 것이다. 메모리가 모자라면 답이 없다.
    void KeepOutput(Span<const Transform3f> pose, const CurveSet& curves) noexcept;

    // 답할 수 있으면 pose와 curves를 결과로 바꾸고 참을 준다. 기억에 없는 본은 입력 그대로다. 같은
    // 본이나 커브의 입력이 다르면 거짓이고 바꾸지 않는다. evaluatesCurves가 거짓이면 curves를 보지
    // 않는다. 오류: 할당 실패.
    Result<bool> Give(const Transform3d& place, Span<const uint16> bones, Span<Transform3f> pose,
                      CurveSet& curves, bool evaluatesCurves) const noexcept;

private:
    bool IsSameInput(const Transform3d& place, Span<const uint16> bones,
                     Span<const Transform3f> pose, const CurveSet& curves) const noexcept;

    // 기억한 본마다 참이다.
    Array<bool> bones_;
    Array<Transform3f> input_;
    Array<Transform3f> output_;
    CurveSet inputCurves_;
    CurveSet outputCurves_;
    Transform3d place_;
    bool isKnown_ = false;
};

} // namespace rocks
