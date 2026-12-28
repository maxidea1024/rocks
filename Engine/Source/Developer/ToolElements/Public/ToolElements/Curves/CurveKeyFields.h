#pragma once

#include <Core/Delegate.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Layout/StackPanel.h>

namespace rocks::ui {

class CurveView;

// 곡선 화면에서 고른 키의 시간과 값을 보이고 고치는 숫자 칸 둘이다(Docs/Design/UiToolkit
// 53.12.5절 규칙 5 — UE SCurveKeyDetailPanel). 도구 막대에 둔다.
//
// - 고른 키들의 값이 서로 다르면 "Multiple Values"로 보이고, 숫자를 넣으면 모두 그 값이 된다.
// - 고칠 키가 없으면 두 칸 다 꺼진다. 한 곡선에서 키를 둘 이상 골랐으면 시간 칸이 꺼진다(같은
//   시간으로 겹치기 때문이다).
// - 두 칸의 폭은 이름과 숫자가 긴 쪽에 맞춘 같은 폭이다. 짧은 숫자로 바뀌어도 좁아지지 않게 가장
//   좁은 폭을 둔다.
// - 확정(Enter나 초점 잃기) 한 번이 편집 묶음 하나다. 보이는 자릿수에서 그대로면 고치지 않는다.
//
// 스레드: UI 스레드 전용이다.
//
// 사용 예:
//   auto fields = SharedPtr<CurveKeyFields>::TryMake(allocator, allocator, shaper, platform);
//   (void)fields.Value()->Initialize(view, SmallFontSize);
//   (void)toolRow->TryAddChild(fields.Value());
class ROCKS_TOOLELEMENTS_API CurveKeyFields final : public StackPanel {
    ROCKS_UI_ELEMENT(CurveKeyFields, StackPanel)

public:
    CurveKeyFields(Allocator& allocator, SharedPtr<TextShaper> shaper, Platform platform) noexcept;
    ~CurveKeyFields() noexcept override;

    // 칸 이름이다. 비우면 "Time"과 "Value"다. 가로가 시간이 아닌 곡선에 쓴다.
    struct Labels {
        Optional<Text> time{};
        Optional<Text> value{};
    };

    // 칸을 만들고 view를 듣기 시작한다. 한 번만 부른다(AlreadyExists). 오류: view나 셰이퍼가
    // 비었거나 글꼴 크기가 양수가 아니면 InvalidArgument, 할당 실패.
    Result<void> Initialize(const SharedPtr<CurveView>& view, float fontSize,
                            const Labels& labels) noexcept;
    Result<void> Initialize(const SharedPtr<CurveView>& view, float fontSize) noexcept;

    // 숫자 칸이다. Initialize 전에는 null이다.
    NumericEntryBox* TimeBox() const noexcept;
    NumericEntryBox* ValueBox() const noexcept;

protected:
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    void ApplyStyles(const UiHostServices& host) noexcept override;

private:
    Result<SharedPtr<NumericEntryBox>> MakeBox(const Text& label, float fontSize) noexcept;
    void Refresh() noexcept;
    void Commit(bool time, double entered) noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    Platform platform_;
    SharedPtr<CurveView> view_;
    DelegateHandle keysChanged_{};
    SharedPtr<NumericEntryBox> time_;
    SharedPtr<NumericEntryBox> value_;
};

} // namespace rocks::ui
