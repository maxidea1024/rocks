#pragma once

#include "AnimationBlendGridTransform.h"

#include <Core/Delegate.h>
#include <Core/Error.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Localization/Text.h>
#include <UiFramework/Controls/SpinCommitReason.h>
#include <UiFramework/Layout/StackPanel.h>

namespace rocks::ui {

class NumericEntryBox;
struct Platform;
class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationBlendGridSource;

// 고른 표본의 축 값 칸이다(Docs/Design/AnimationBlend 10.5.1절). 축마다 하나이고, 표본이 없으면
// 접힌다. 칸을 끌거나 숫자를 넣으면 그 축만 옮긴다. 끌기 하나와 확정 하나가 저마다 편집 묶음
// 하나다. 넣은 값은 범위로 자르고, 축이 snapToGrid면 눈금에 붙인다.
//
// 자료는 AnimationBlendGridSource로 빌린다. 소스가 먼저 사라지면 그 전에 Show(nullptr, {})를
// 부른다. 스레드: UI 스레드 전용이다.
//
// 사용 예:
//   auto fields = SharedPtr<AnimationBlendGridFields>::TryMake(allocator, allocator, shaper);
//   (void)fields.Value()->Initialize(ui::SmallFontSize, platform);
//   fields.Value()->Show(&blend, view.Selected());   // 고른 표본이나 소스가 바뀔 때마다
class AnimationBlendGridFields final : public ui::StackPanel {
    ROCKS_UI_ELEMENT(AnimationBlendGridFields, ui::StackPanel)

public:
    using RefusedHandler = Delegate<void(ErrorCode)>;

    AnimationBlendGridFields(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~AnimationBlendGridFields() noexcept override;

    // platform은 칸의 복사와 붙이기가 쓰는 클립보드다. 한 번만 부른다(AlreadyExists). 셰이퍼가
    // 없거나 글꼴 크기가 양수가 아니면 InvalidArgument다.
    //
    // onlyAxis를 주면 그 축의 칸만 이름 없이 만든다. 축마다 한 줄인 속성 화면이 쓴다. 그때 칸은
    // 줄의 폭을 다 쓴다. 그 축이 축의 수보다 크면 InvalidArgument다.
    Result<void> Initialize(float fontSize, const ui::Platform& platform,
                            const Optional<uint32>& onlyAxis = {}) noexcept;
    // 보일 표본이다. 지금 값을 다시 읽는다. 칸을 끄는 동안 같은 표본이면 칸의 값을 건드리지 않고,
    // 다른 표본이면 끌기를 취소한다.
    void Show(AnimationBlendGridSource* source, const Optional<uint32>& sample) noexcept;
    // 확정한 값으로 옮기지 못했을 때다(다른 표본과 같은 자리면 AlreadyExists). 칸은 앞의 값으로
    // 돌아간 뒤다. 끄는 동안에는 부르지 않는다.
    void SetOnMoveRefused(RefusedHandler&& handler) noexcept;

    // 숫자 칸이다. Initialize 전이거나 만들지 않은 축이면 null이다.
    ui::NumericEntryBox* Box(uint32 axis) const noexcept;

protected:
    void ApplyStyles(const ui::UiHostServices& host) noexcept override;

private:
    struct Field {
        SharedPtr<ui::NumericEntryBox> box;
        // 이름을 보이지 않는 칸이면 null이다.
        SharedPtr<ui::TextLabel> label;
        // 마지막으로 보인 소스의 값이다.
        Optional<double> shown{};
    };

    Result<void> MakeField(uint32 axis, const ui::Platform& platform, bool isOnly) noexcept;
    // isOther면 앞에 보인 것과 다른 표본이다. 치던 글을 버린다.
    Result<void> RefreshField(uint32 axis, bool isOther) noexcept;
    void Refresh(bool isOther = false) noexcept;
    // 고른 표본의 축 값이다. 표본이나 축이 없어졌으면 비어 있다.
    Optional<double> CurrentValue(uint32 axis) const noexcept;
    Result<void> MoveTo(uint32 axis, double value) noexcept;
    void BeginDrag(uint32 axis) noexcept;
    void Drag(uint32 axis, double value) noexcept;
    void EndDrag(bool apply) noexcept;
    // 끌기를 취소하고 칸이 쥔 포인터를 놓는다.
    void CancelDrag() noexcept;
    void Commit(uint32 axis, double value, ui::SpinCommitReason reason) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    float fontSize_ = 0.0f;
    AnimationBlendGridSource* source_ = nullptr;
    Optional<uint32> sample_;
    Field fields_[AnimationBlendGridAxes];
    RefusedHandler onRefused_;
    // 끄는 칸의 축과 처음 값이다. 비어 있지 않으면 소스의 편집 묶음이 열려 있다.
    Optional<uint32> draggedAxis_;
    double dragStart_ = 0.0;
};

} // namespace rocks::editor
