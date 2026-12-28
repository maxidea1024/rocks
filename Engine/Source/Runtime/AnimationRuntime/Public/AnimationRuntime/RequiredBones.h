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
// ∪ 나머지 소켓 본 ∪ componentBones → 부모를 채운다.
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

// bones와 그 조상만 담은 목록을 out에 만든다(3.4절). 본 몇 개의 변환만 필요할 때 쓴다. 소켓 본을
// 더하지 않으며 Evaluate와 Component가 같다. 가상 본이면 그 대상 본과 조상도 넣는다. bones는
// PoseSkeleton 본 번호이고 순서와 중복은 상관없다.
//
// 사용 예:
//   const uint16 hands[] = {leftHand, rightHand};
//   if (auto built = BuildBoneChains(skeleton, hands, required); !built) { return built; }
//
// 오류와 실패했을 때의 out은 BuildRequiredBones와 같다.
ROCKS_ANIMATIONRUNTIME_API Result<void> BuildBoneChains(const PoseSkeleton& skeleton,
                                                        Span<const uint16> bones,
                                                        RequiredBones& out) noexcept;

// source의 평가 목록에서 marks가 0이 아닌 본만 남긴 목록을 out에 만든다(3.4절). 본 일부만 덮는
// pose를 계산할 때 쓴다. Evaluate와 Component가 같다. out의 용량이 충분하면 할당하지 않는다.
//
// 사용 예:
//   if (auto kept = FilterRequiredBones(required, armMarks.View(), armBones); !kept) {
//       return kept;
//   }
//
// 오류: 할당 실패. 그때 out은 그대로다.
// 계약(ROCKS_ASSERT): marks는 메시 본마다 하나이고 source와 out은 다른 객체다.
// 검사하지 않는 전제: 표시한 본의 조상과, 가상 본이면 그 대상도 표시돼 있다(BuildBoneChains가 이런
// 본을 준다).
ROCKS_ANIMATIONRUNTIME_API Result<void> FilterRequiredBones(const RequiredBones& source,
                                                            Span<const uint8> marks,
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

    // component 변환을 채울 본이다(Evaluate ∪ 나머지 소켓 본 ∪ componentBones + 부모).
    Span<const uint16> Component() const noexcept {
        return component_.View();
    }

    // bone이 평가 목록에 있으면 참이다(이진 탐색).
    bool Contains(uint32 bone) const noexcept;

private:
    friend ROCKS_ANIMATIONRUNTIME_API Result<void>
    BuildRequiredBones(const PoseSkeleton& skeleton, const RequiredBonesInput& input,
                       RequiredBones& out) noexcept;
    friend ROCKS_ANIMATIONRUNTIME_API Result<void> BuildBoneChains(const PoseSkeleton& skeleton,
                                                                   Span<const uint16> bones,
                                                                   RequiredBones& out) noexcept;
    friend ROCKS_ANIMATIONRUNTIME_API Result<void> FilterRequiredBones(const RequiredBones& source,
                                                                       Span<const uint8> marks,
                                                                       RequiredBones& out) noexcept;

    Array<uint16> evaluate_;
    Array<uint16> component_;
};

} // namespace rocks
