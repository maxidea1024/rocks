#pragma once

#include <Animation/Blend/AnimationBlendAxis.h>
#include <Animation/Blend/AnimationBlendDiagonal.h>
#include <Animation/Blend/AnimationBlendSample.h>
#include <AnimationTools/AnimationBlendSampleMove.h>
#include <Core/Containers/Span.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>

namespace rocks::editor {

// 격자 화면이 읽고 고치는 블렌드다(Docs/Design/AnimationBlend 10.5.3절). 화면은 에셋을 모른다.
// 에셋 편집기가 구현하고, 시험은 배열로 구현한다.
//
// 돌려준 Span은 소스를 바꾸기 전까지만 쓴다. 스레드: UI 스레드 전용이다.
class AnimationBlendGridSource {
public:
    // 아래 값 가운데 하나라도 바뀌면 달라지는 번호다. 화면이 프레임마다 확인한다.
    virtual uint64 Revision() noexcept = 0;

    virtual Span<const AnimationBlendAxis> Axes() const noexcept = 0;
    virtual Span<const AnimationBlendSample> Samples() const noexcept = 0;
    virtual bool UsesGrid() const noexcept = 0;
    virtual AnimationBlendDiagonal Diagonal() const noexcept = 0;
    // 배치에 관한 문제(AxisCount, AxisRange, AxisGrid, NoSamples, TooManySamples, SamplePosition,
    // DuplicatePosition, Diagonal)가 하나라도 있으면 참이다. 참인 동안 화면은 삼각형과 가중을
    // 그리지 않는다. 문제가 있는데 거짓이면 계약 위반이다(BuildAnimationBlendLayout의 assert).
    virtual bool HasPlacementIssue() const noexcept = 0;

    // 아래 다섯은 번호가 지금 축이나 표본의 수 이상이면 빈 값이다. 화면은 바뀐 것을 다시 읽기 전의
    // 번호로 물을 수 있다.

    // 축의 이름이다. 이름이 없으면 빈 Text다(화면이 "Horizontal"이나 "Vertical"로 보인다).
    virtual Text AxisName(uint32 axis) const noexcept = 0;
    // 표본의 클립이다. 없으면 null이다. 화면은 같은 번호의 표본이 다른 표본으로 바뀐 것을 이것과
    // 자리로 안다.
    virtual AssetId SampleClip(uint32 sample) const noexcept = 0;
    // 표본의 클립 이름이다. 클립이 없으면 빈 Text다.
    virtual Text SampleName(uint32 sample) const noexcept = 0;
    // 표본이 무효인 까닭이다. 문제가 없으면 빈 Text다.
    virtual Text SampleIssue(uint32 sample) const noexcept = 0;
    // 한 장만 쓰는 표본의 프레임 번호다. 한 장이 아니면 비어 있다.
    virtual Optional<int32> SampleFrame(uint32 sample) const noexcept = 0;

    // ---- 편집 묶음 ----
    //
    // 화면은 BeginEdit, MoveSample 여러 번, EndEdit의 차례로 부른다. 묶음은 겹치지 않는다. 묶음
    // 하나가 실행 취소 한 단계다.

    // 묶음을 연다. label은 실행 취소 목록에 보이는 이름이다. 이미 열린 묶음이 있으면 거짓이고
    // 아무것도 하지 않는다(두 손가락으로 함께 끌 때). 거짓이면 MoveSample과 EndEdit를 부르지
    // 않는다.
    virtual bool BeginEdit(const Text& label) noexcept = 0;
    // 표본을 옮긴다. 지금 값이 아니라 BeginEdit 때의 값에서 옮긴다(앞의 움직임이 쌓이지 않는다).
    // 오류: 다른 표본과 같은 자리 AlreadyExists, 나머지는 AnimationBlendDraft::MoveSamples와 같다.
    // 실패하면 소스는 앞의 자리 그대로다.
    virtual Result<void> MoveSample(const AnimationBlendSampleMove& move) noexcept = 0;
    // 묶음을 닫는다. apply가 거짓이면 BeginEdit 때로 되돌린다.
    virtual void EndEdit(bool apply) noexcept = 0;

protected:
    ~AnimationBlendGridSource() = default;
};

} // namespace rocks::editor
