#pragma once

#include <Animation/Blend/AnimationBlend.h>
#include <Animation/Blend/AnimationBlendValidation.h>
#include <AnimationTools/AnimationBlendDraftClip.h>
#include <Base/Compiler.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Optional.h>
#include <Core/Result.h>

namespace rocks {

#if ROCKS_WITH_EDITOR_DATA

class AnimationBlendDraft;

// 블렌드에 놓을 클립 하나다(Docs/Design/AnimationBlend 10.5.4절).
struct AnimationBlendPlacedClip {
    AnimationBlendDraftClip clip{};
    // 축마다 클립에서 잰 값이다(AnalyzeAnimationClip). 비어 있으면 놓은 자리를 쓴다.
    Optional<float> measured[AnimationBlendMaxAxes]{};
};

// 놓는 자리다.
struct AnimationBlendPlacement {
    Span<const AnimationBlendPlacedClip> clips{};
    // 축 값이다. 붙일 눈금이 있으면 이미 붙인 값이다. 축이 하나면 y는 보지 않는다.
    Vec2 position{};
    // 포인터 아래의 표본이다. 없으면 AnimationBlendNoIndex다.
    uint32 sample = AnimationBlendNoIndex;
};

// 놓은 결과다. failedClip이 아닌 번호는 초안의 표본 번호다.
struct AnimationBlendPlaced {
    // 클립을 바꾼 표본이다. 더했으면 AnimationBlendNoIndex다.
    uint32 replaced = AnimationBlendNoIndex;
    // 더한 첫 표본이다. 나머지는 준 순서대로 뒤에 있다. 바꿨으면 AnimationBlendNoIndex다.
    uint32 firstAdded = AnimationBlendNoIndex;
    // AlreadyExists일 때 그 자리에 있던 표본이다. 함께 놓은 앞의 클립일 수도 있다(firstAdded부터의
    // 번호). 모르면 AnimationBlendNoIndex다.
    uint32 blocker = AnimationBlendNoIndex;
    // 놓지 못한 클립의 번호다(clips 안). 클립의 탓이 아니면 AnimationBlendNoIndex다.
    uint32 failedClip = AnimationBlendNoIndex;
};

// 클립을 초안에 놓고 마무리(Finish)한다. 하나를 표본 위에 놓으면(sample이거나 position과 같은
// 자리의 표본, 둘이 다르면 뒤의 것) 그 표본의 클립을 바꾸고, 그 밖에는 모두 더한다.
//
// 더할 자리는 축마다 잰 값, 없으면 position이다. 이미 찬 자리면 재지 않은 축에서 가장 가까운 빈
// 눈금을 찾는다. 거리는 칸 수로 재고, 같으면 x, y의 순으로 작은 것이 먼저다. 잰 값은 옮기지 않는다.
//
// 사용 예:
//   AnimationBlendPlaced placed;
//   auto done = PlaceAnimationBlendClips(draft, {.clips = clips, .position = drop}, placed);
//
// 오류: 클립이 없거나 position이 유한하지 않음 InvalidArgument, 축의 수나 범위를 쓸 수 없거나 빈
// 눈금을 찾을 축의 눈금이 0칸 NotReady, 잰 자리가 이미 참 AlreadyExists(blocker), 빈 눈금이 없음
// CapacityExceeded, 나머지는 AnimationBlendDraft::AddSample, ReplaceClip과 같다. 실패하면 초안에
// 앞의 클립들이 남아 있을 수 있다. 부르는 쪽이 초안을 버린다.
ROCKS_ANIMATIONTOOLS_API Result<void>
PlaceAnimationBlendClips(AnimationBlendDraft& draft, const AnimationBlendPlacement& placement,
                         AnimationBlendPlaced& out) noexcept;

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace rocks
