#pragma once

#include "../Curves/AnimationCurveEditing.h"

namespace rocks::editor {

class AnimationCompositionEdits;

// 컴포지션의 커브를 커브의 화면에 준다(Docs/Design/AnimationComposition 13.16.9절). 값도 묶음도
// edits의 것이다. edits가 이 객체보다 오래 산다. UI 스레드 전용이다.
class AnimationCompositionCurveEditing final : public AnimationCurveEditing {
public:
    explicit AnimationCompositionCurveEditing(AnimationCompositionEdits& edits) noexcept
        : edits_(edits) {
    }

    uint64 Revision() noexcept override;
    bool CanEdit() const noexcept override;
    bool IsEditing() const noexcept override;
    Allocator& GetAllocator() const noexcept override;
    NamePool* Names() const noexcept override;
    ObjectHandle Skeleton() const noexcept override;

    const AnimationCurveDraft& Draft() const noexcept override;
    const AnimationCurveDraft& Stored() const noexcept override;
    double Length() const noexcept override;
    FrameRate TimelineRate() const noexcept override;
    Text NameText(Name name) const noexcept override;
    Text IssueText(uint32 curve) const noexcept override;
    bool IsTimeStretchCurve(uint32 curve) const noexcept override;

    uint32 CurveNumber(uint32 curve) const noexcept override;
    Optional<uint32> FindCurve(uint32 number) const noexcept override;
    Optional<uint32> FindStoredCurve(uint32 number) const noexcept override;
    uint32 NewCurveNumber(uint32 id) const noexcept override;

    Result<void> Edit(StringView title, const AnimationCurveEdit& edit) noexcept override;
    bool BeginEdit() noexcept override;
    Result<void> Preview(StringView title, const AnimationCurveEdit& edit) noexcept override;
    void EndEdit(bool applied) noexcept override;

private:
    AnimationCompositionEdits& edits_;
};

} // namespace rocks::editor
