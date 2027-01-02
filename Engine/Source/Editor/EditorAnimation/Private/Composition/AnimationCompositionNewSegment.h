#pragma once

#include <Animation/AnimationClip.h>
#include <Animation/Composition/AnimationCompositionSegment.h>
#include <AnimationTools/AnimationCompositionDraftClip.h>
#include <AnimationTools/AnimationCompositionSegmentIndex.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>

namespace rocks {

class AnimationCompositionDraft;

} // namespace rocks

// 붙이기와 끌어 놓기가 함께 쓰는, 세그먼트를 넣고 클립을 바꾸는 방법이다(Docs/Design/
// AnimationComposition 13.14.6, 13.14.7절).
namespace rocks::editor {

class AnimationCompositionEdits;

// 새로 넣을 세그먼트다.
struct AnimationCompositionNewSegment {
    AnimationCompositionDraftClip clip{};
    AdditiveType additiveType = AdditiveType::None;
    // 구간, 배율, 반복이다. 비어 있으면 클립 전체를 한 번 쓴다.
    Optional<AnimationCompositionSegment> value{};
};

// 클립을 열어 out의 clip과 additiveType을 채운다. 놓을 수 없으면 그 까닭이고, 놓을 수 있으면 빈
// Text다. 가산 종류는 보지 않는다.
Text ReadAnimationCompositionNewSegment(AnimationCompositionEdits& edits, AssetId clip,
                                        AnimationCompositionNewSegment& out) noexcept;

// segments 가운데 가산 종류가 줄과 다른 첫째다. 줄에 종류를 정하는 세그먼트가 없으면 segments의
// 첫째와 견준다. track은 edits의 줄이고, 비어 있으면 새 줄이다. 모두 맞으면 비어 있다.
Optional<uint32>
FindOtherAdditiveType(const AnimationCompositionEdits& edits, const Optional<uint32>& track,
                      Span<const AnimationCompositionNewSegment> segments) noexcept;

// at의 클립을 replacement로 바꿀 수 없는 까닭이다. 바꿀 수 있으면 빈 Text다. 자식이면 부모의 같은
// 클립을 쓰는 세그먼트가 함께 바뀌므로 그 줄까지 본다.
Text FindAnimationCompositionReplaceProblem(
    const AnimationCompositionEdits& edits, AnimationCompositionSegmentIndex at,
    const AnimationCompositionNewSegment& replacement) noexcept;

// at의 클립을 replacement로 바꾼다. 실행 취소 한 단계다. 자식이면 바꾸기로 적고, 부모의 클립을 주면
// 바꾸기를 지운다. 오류: AnimationCompositionEdits::Edit과 Substitute의 오류(이미 알렸다).
Result<void>
ReplaceAnimationCompositionClip(AnimationCompositionEdits& edits,
                                AnimationCompositionSegmentIndex at,
                                const AnimationCompositionNewSegment& replacement) noexcept;

// 넣은 결과다.
struct AnimationCompositionInserted {
    explicit AnimationCompositionInserted(Allocator& allocator) noexcept : ids(allocator) {
    }

    uint32 track = 0;
    // 첫째가 놓인 시작(초)이다.
    double start = 0.0;
    // 넣은 것의 안쪽 번호(AnimationCompositionDraft::SegmentId)다.
    Array<uint32> ids;
};

// segments를 track에 time(초)부터 차례로 이어 넣는다. 뒤의 것은 앞에 넣은 것이 실제로 끝나는 자리에
// 넣는다. draft에 줄이 없으면 newSlot의 줄을 만들어 넣고 track은 보지 않는다. 오류: 초안의 오류.
// 실패하면 draft는 앞의 것만 들어간 채다. 편집 하나(AnimationCompositionEdits::Edit)의 안에서
// 부르면 버려진다.
Result<void> InsertAnimationCompositionSegments(AnimationCompositionDraft& draft, uint32 track,
                                                double time, Name newSlot,
                                                Span<const AnimationCompositionNewSegment> segments,
                                                AnimationCompositionInserted& out) noexcept;

} // namespace rocks::editor
