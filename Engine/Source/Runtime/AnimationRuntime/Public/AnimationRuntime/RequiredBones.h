#pragma once

#include <AnimationRuntime/RequiredBonesInput.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

namespace rocks {

class PoseSkeleton;
class RequiredBones;

// skeleton의 한 LOD 필요 본 목록 둘을 out에 만든다(Docs/Design/AnimationRuntime 3.4절, UE
// ComputeRequiredBones 순서).
//
// 차례: 평가 목록 = LOD 필요 본 ∪ 가상 본과 그 원본·대상 ∪ extraBones → excludedBones를 뺀다 → 늘
// 애니메이션하는 소켓 본과 extraAfterExclusion을 더한다 → 부모를 채운다. component 목록 = 평가 목록
// ∪ 나머지 소켓 본 → 부모를 채운다.
//
// 사용 예:
//   RequiredBonesInput input;
//   input.lodRequiredBones = lod.requiredBones.View();
//   RequiredBones bones(allocator);
//   if (auto built = BuildRequiredBones(skeleton, input, bones); !built) {
//       ...
//   }
//
// 오류: 입력 번호가 skeleton.BoneCount() 이상이면 InvalidArgument, 할당 실패는 그 오류다. 실패하면
// out은 그대로다.
ROCKS_ANIMATIONRUNTIME_API Result<void> BuildRequiredBones(const PoseSkeleton& skeleton,
                                                           const RequiredBonesInput& input,
                                                           RequiredBones& out) noexcept;

// 한 LOD에서 계산할 본 목록 둘이다(Docs/Design/AnimationRuntime 3.4절, UE ComputeRequiredBones의
// RequiredBones·FillComponentSpaceTransformsRequiredBones). 두 목록 모두 오름차순·중복 없음이고
// 부모를 포함하므로 부모가 늘 앞이다.
//
// 수명: 할당기는 이 객체보다 오래 살아야 한다. 스레드: 만든 뒤에는 여러 스레드가 읽어도 된다.
class ROCKS_ANIMATIONRUNTIME_API RequiredBones {
public:
    explicit RequiredBones(Allocator& allocator) noexcept;
    RequiredBones(RequiredBones&&) noexcept = default;
    RequiredBones& operator=(RequiredBones&&) noexcept = default;

    // 애니메이션을 평가할 본이다.
    Span<const uint16> Evaluate() const noexcept {
        return evaluate_.View();
    }

    // component 변환을 채울 본이다(Evaluate ∪ 나머지 소켓 본 + 부모).
    Span<const uint16> Component() const noexcept {
        return component_.View();
    }

    // bone이 평가 목록에 있으면 참이다(이진 탐색).
    bool Contains(uint32 bone) const noexcept;

private:
    friend Result<void> BuildRequiredBones(const PoseSkeleton& skeleton,
                                           const RequiredBonesInput& input,
                                           RequiredBones& out) noexcept;

    Array<uint16> evaluate_;
    Array<uint16> component_;
};

} // namespace rocks
