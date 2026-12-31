#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <Localization/Loc.h>
#include <UiCore/Element.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Controls/SpinCommitReason.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class CheckBox;
class Frame;
class SpinBox;
class TextLabel;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationGraphCurveList;
struct AnimationGraphCurve;

// AnimationGraphCurveList의 행이다(Docs/Design/AnimationGraph 27.6절): 이름, 종류의 아이콘, 값,
// Override. 칸의 자리는 열 머리를 따른다. 목록이 행을 다시 쓰므로 Bind가 커브를 바꾼다. UI 스레드
// 전용이다.
class AnimationGraphCurveRow final : public ui::Element {
    ROCKS_UI_ELEMENT(AnimationGraphCurveRow, ui::Element)

public:
    AnimationGraphCurveRow(Allocator& allocator, AnimationGraphCurveList& list) noexcept;
    ~AnimationGraphCurveRow() noexcept override;

    // 오류: 두 번 AlreadyExists, 할당과 글자의 오류.
    Result<void> Initialize() noexcept;
    // item의 커브를 보인다. 오류: Initialize 전이거나 목록에 없는 키 NotReady, 글자의 오류.
    Result<void> Bind(ui::TableItem item) noexcept;
    // 값과 Override를 커브의 지금 상태에 맞춘다. 끌거나 치는 중인 값은 그대로 둔다.
    Result<void> SyncValue() noexcept;

    const ui::TableItem& Item() const noexcept {
        return item_;
    }

    Name Curve() const noexcept {
        return curve_;
    }

    ui::TextLabel* NameLabel() const noexcept;
    ui::Frame* MorphTargetIcon() const noexcept;
    ui::Frame* MaterialIcon() const noexcept;
    ui::SpinBox* Weight() const noexcept;
    ui::CheckBox* Override() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    Result<void> BuildName() noexcept;
    Result<SharedPtr<ui::Frame>> MakeIcon(ui::VectorImageKey image,
                                          const TextLiteral& toolTip) noexcept;
    Result<void> BuildWeight() noexcept;
    Result<void> BuildOverride() noexcept;
    Result<void> ShowName(const AnimationGraphCurve& curve) noexcept;
    Result<void> ShowWeight(const AnimationGraphCurve& curve) noexcept;
    void HandleDragBegin() noexcept;
    void HandleChanged(double value) noexcept;
    void HandleCommitted(double value, ui::SpinCommitReason reason) noexcept;
    // 상태에 맞추고 실패를 Warning으로 남긴다.
    void Resync() noexcept;

    Allocator& allocator_;
    AnimationGraphCurveList& list_;
    SharedPtr<ui::TextLabel> name_;
    SharedPtr<ui::Frame> morphTarget_;
    SharedPtr<ui::Frame> material_;
    SharedPtr<ui::SpinBox> weight_;
    SharedPtr<ui::CheckBox> override_;
    ui::TableItem item_{};
    Name curve_{};
    // 값 칸이 보이는 커브와 마지막으로 넣은 값이다. 고치는 동안 행이 다른 커브를 받아도 확정은 앞
    // 커브의 것이다.
    Name weightCurve_{};
    float shownWeight_ = 0.0f;
    bool isDragging_ = false;
    bool isCanceled_ = false;
    // 글을 치는 동안 휠로 바꿨다.
    bool isWheeled_ = false;
};

} // namespace rocks::editor
