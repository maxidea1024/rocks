#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>

namespace rocks {

// BuildRequiredBones의 입력이다(Docs/Design/AnimationRuntime 3.4절 — UE ComputeRequiredBones 순서).
// 모두 PoseSkeleton 본 번호이고 순서·중복은 상관없다. span이 가리키는 것은 호출이 끝날 때까지 살아
// 있어야 한다.
struct RequiredBonesInput {
    // 그 LOD의 SkinnedRenderLod::requiredBones다.
    Span<const uint16> lodRequiredBones{};
    // 숨김 제거 앞에 더할 본이다(물리 body·follower — UE GetPhysicsRequiredBones 등).
    Span<const uint16> extraBones{};
    // 뺄 본이다(숨긴 본과 그 자식 — 쓰는 쪽이 가시성으로 만든다, UE ExcludeHiddenBones).
    Span<const uint16> excludedBones{};
    // 숨김 제거 뒤에 더할 본이다(그림자 shape 등 — UE GetShadowShapeRequiredBones).
    Span<const uint16> extraAfterExclusion{};
    // 평가하지 않고 component 변환만 채울 본이다. 그리는 LOD가 평가하는 LOD보다 자세할 때, 빠진
    // 본이 기준 local로 부모를 따르게 한다(Docs/Design/Polyte 8.1.1절).
    Span<const uint16> componentBones{};
};

} // namespace rocks
