#pragma once

#include <Animation/AnimationClip.h>
#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Text/Name.h>

namespace rocks {

#if ROCKS_WITH_EDITOR_DATA

// float 커브를 고치는 초안이다(Docs/Design/AnimationComposition 13.16.3절). 클립과 컴포지션이 함께
// 쓴다. 에셋은 건드리지 않는다. 쓰는 쪽이 결과를 한 트랜잭션으로 에셋에 쓴다.
//
// 커브 하나는 바꾸지 않는 값을 함께 쥔다. 초안을 떠도 키를 복사하지 않고, 고칠 때만 그 커브를 새로
// 만든다. 그래서 두 초안의 커브가 같은 것을 가리키면 값이 같다.
//
// 사용 예:
//   AnimationCurveDraft draft(allocator);
//   if (auto read = draft.Read(composition.curves.View()); !read) { return read; }
//   auto added = draft.AddCurve(name, false);
//   if (!added) { return Result<void>::Failure(added.Error()); }
//   if (auto set = draft.SetCurve(added.Value(), curve); !set) { return set; }
//   ... draft.CopyTo(composition.curves)
//
// 번호는 부르기 직전의 자리다. 어느 함수든 실패하면 초안은 그대로다.
// 공통 오류: 없는 번호 InvalidArgument, 할당 실패. 함수의 설명에는 그 밖의 오류만 적는다.
// 스레드: 한 스레드에서만 쓴다. 어느 스레드든 된다. Curve가 준 값은 다른 스레드가 읽어도 된다.
class ROCKS_ANIMATIONTOOLS_API AnimationCurveDraft final {
public:
    // 없는 커브의 안쪽 번호다(CurveId).
    static constexpr uint32 NoId = NumericLimits<uint32>::Max();

    explicit AnimationCurveDraft(Allocator& allocator) noexcept;

    // 고칠 값을 떠 온다. 앞의 내용은 버린다. 규칙을 어긴 커브(겹치는 이름)도 읽는다.
    Result<void> Read(Span<const ClipCurve> curves) noexcept;
    // other의 지금 값을 안쪽 번호까지 그대로 떠 온다. 앞의 내용은 버린다. 커브의 값은 함께 쥔다.
    Result<void> CopyFrom(const AnimationCurveDraft& other) noexcept;
    // 지금 값을 out의 뒤에 복사해 덧붙인다. 실패하면 out에 앞부분이 남을 수 있다.
    Result<void> CopyTo(Array<ClipCurve>& out) const noexcept;

    uint32 CurveCount() const noexcept {
        return static_cast<uint32>(curves_.Size());
    }

    // 없는 번호면 null이다. 값은 바뀌지 않는다. 초안을 고쳐도 받은 것은 그대로다.
    SharedPtr<const ClipCurve> Curve(uint32 index) const noexcept;
    // 자리가 바뀌어도 같은 커브면 같은 번호다. Read는 읽은 순서로 0부터 준다. 지운 번호를 다시 쓰지
    // 않는다. 없는 자리면 NoId다.
    uint32 CurveId(uint32 index) const noexcept;
    // 이름이 name(대소문자 무시)인 첫 커브다.
    Optional<uint32> FindCurve(Name name) const noexcept;

    // 커브를 끝에 더하고 번호를 돌려준다. 메타데이터면 0초에 값이 1인 키 하나를 갖는다. 오류: 쓸 수
    // 없는 이름 InvalidArgument, 있는 이름 AlreadyExists.
    Result<uint32> AddCurve(Name name, bool isMetadata) noexcept;
    Result<void> RemoveCurves(Span<const uint32> curves) noexcept;
    // 대소문자만 바꿀 수도 있다. 오류: 쓸 수 없는 이름 InvalidArgument, 다른 커브의 이름
    // AlreadyExists.
    Result<void> RenameCurve(uint32 curve, Name name) noexcept;
    // 메타데이터로 바꾸면 키를 지우고 0초에 값이 1인 키 하나를 넣는다. 커브로 바꾸면 키는 그대로다.
    // 이미 그것이면 아무 일도 하지 않는다.
    Result<void> SetMetadata(uint32 curve, bool isMetadata) noexcept;
    // 키, 범위 밖의 방식, 기본값을 모두 value로 바꾼다. 오류: 메타데이터 Unsupported.
    Result<void> SetCurve(uint32 curve, const TangentCurve& value) noexcept;

private:
    // 그 자리의 커브를 복사해 edit로 고친 것으로 바꾼다.
    template <class Edit>
    Result<void> Change(uint32 curve, Edit&& edit) noexcept;

    Array<SharedPtr<const ClipCurve>> curves_;
    // curves_와 짝이 맞는 안쪽 번호다.
    Array<uint32> ids_;
    uint32 nextId_ = 0;
};

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace rocks
