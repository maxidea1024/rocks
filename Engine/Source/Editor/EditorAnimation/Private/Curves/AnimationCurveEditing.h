#pragma once

#include <AnimationTools/AnimationCurveDraft.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <Core/Time/FrameRate.h>
#include <Localization/Text.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class NamePool;

} // namespace rocks

namespace rocks::editor {

// 커브의 초안을 고치는 함수다. 실패하면 에셋은 그대로다.
using AnimationCurveEdit = Delegate<Result<void>(AnimationCurveDraft&)>;

// 커브의 화면(줄, 명령, Curve Editor)이 읽고 고치는 것이다(Docs/Design/AnimationComposition
// 13.16.9절). 화면은 커브가 어느 에셋의 것인지 모른다. 컴포지션의 것은
// AnimationCompositionCurveEditing이고, 클립의 편집기도 같은 화면을 쓴다.
//
// 커브는 두 가지로 가리킨다. 자리는 Draft의 번호이고 편집마다 바뀐다. 번호는 편집하고 실행 취소하고
// 이름을 바꿔도 같은 것을 가리킨다.
//
// 사용 예(커브 하나를 지운다):
//   (void)editing.Edit("Remove Curve", AnimationCurveEdit::CreateLambda(
//       [&](AnimationCurveDraft& draft) noexcept {
//           return draft.RemoveCurves(Span<const uint32>(&curve, 1));
//       }));
//
// UI 스레드 전용이다.
class AnimationCurveEditing {
public:
    virtual ~AnimationCurveEditing() = default;

    // 에셋이 바뀌었으면 다시 읽고 값의 번호를 돌려준다. 값이 바뀔 때마다 커진다.
    virtual uint64 Revision() noexcept = 0;
    virtual bool CanEdit() const noexcept = 0;
    // 끄는 묶음이 열려 있는지다. 다른 화면이 연 것도 참이다.
    virtual bool IsEditing() const noexcept = 0;
    virtual Allocator& GetAllocator() const noexcept = 0;
    // 새 이름을 만드는 곳이다. 문서를 놓았으면 null이다.
    virtual NamePool* Names() const noexcept = 0;
    // 에셋의 스켈레톤이다. 고르지 않았으면 null이다.
    virtual ObjectHandle Skeleton() const noexcept = 0;

    // ---- 읽기 ----

    // 지금 보일 값이다. 다음 Revision이나 편집까지 산다. 커브의 값(Curve)은 더 오래 쥐어도 된다.
    virtual const AnimationCurveDraft& Draft() const noexcept = 0;
    // 에셋에 있는 값이다. 끄는 동안에는 끌기 전의 값이다. Preview가 이 값에서 시작한다.
    virtual const AnimationCurveDraft& Stored() const noexcept = 0;
    // 타임라인의 길이(초)다.
    virtual double Length() const noexcept = 0;
    // 눈금의 frame rate다.
    virtual FrameRate TimelineRate() const noexcept = 0;
    // 이름의 글이다. None이면 빈 Text다.
    virtual Text NameText(Name name) const noexcept = 0;
    // Draft의 curve가 가진 문제의 글이다. 없으면 빈 Text다.
    virtual Text IssueText(uint32 curve) const noexcept = 0;
    // 에셋이 Draft의 curve로 시간을 늘이는지다. 지우면 그 설정이 비워진다. 클립이면 거짓이다.
    virtual bool IsTimeStretchCurve(uint32 curve) const noexcept = 0;

    // ---- 번호 ----

    // Draft의 자리에 있는 커브의 번호다. 없는 자리면 AnimationCurveDraft::NoId다.
    virtual uint32 CurveNumber(uint32 curve) const noexcept = 0;
    // 번호의 커브가 있는 자리다. 없어졌으면 비어 있다.
    virtual Optional<uint32> FindCurve(uint32 number) const noexcept = 0;
    // Stored의 자리다. Preview에 줄 자리를 찾을 때 쓴다.
    virtual Optional<uint32> FindStoredCurve(uint32 number) const noexcept = 0;
    // Edit에 준 함수 안에서 더한 커브의 번호를 미리 안다. id는 초안의 CurveId다. 편집이 되면 그
    // 번호가 된다.
    virtual uint32 NewCurveNumber(uint32 id) const noexcept = 0;

    // ---- 편집 ----

    // edit를 에셋에 쓴다. title은 실행 취소 목록에 보이는 이름이다. 값이 그대로면 기록하지 않는다.
    // 실패는 이 객체가 알린다. 그 알림이 창을 닫을 수 있다. 오류: 묶음이 열려 있음 Busy, 고칠 수
    // 없음 PermissionDenied, edit와 쓰기의 오류.
    virtual Result<void> Edit(StringView title, const AnimationCurveEdit& edit) noexcept = 0;
    // 끄는 묶음을 연다. 다른 화면이 이미 열었으면 거짓이다. 그때는 EndEdit을 부르지 않는다.
    virtual bool BeginEdit() noexcept = 0;
    // 열린 묶음 안에서 Stored에 edit를 한 것을 보일 값으로 삼는다. 앞의 Preview에 더하지 않으므로
    // 이 묶음에서 바뀐 커브를 모두 다시 쓴다. 묶이지 않은 edit면 끌기 전의 값이다. title은 묶음을
    // 닫을 때까지 산다. 오류는 Edit과 같고, 실패하면 앞의 값이 남는다.
    virtual Result<void> Preview(StringView title, const AnimationCurveEdit& edit) noexcept = 0;
    // 묶음을 닫는다. applied면 보이던 값을 한 단계로 쓴다. 실패는 이 객체가 알린다.
    virtual void EndEdit(bool applied) noexcept = 0;
};

} // namespace rocks::editor
