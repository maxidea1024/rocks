#pragma once

#include <Core/Delegate.h>
#include <Core/Math/Interval.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <ToolElements/Distributions/DistributionSource.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Numeric/NumericUnitOptions.h>

namespace rocks::ui {

class ColorPickerButton;
class ColorThemeStore;
class ComboButton;
class EditListener;
class CurvePreview;
class DistributionCustomContent;
class Frame;
class GradientEditor;
class NumericEntryBox;
class TextShaper;
class UiTimer;
struct DistributionParts;

// 값을 정하는 방식(상수·범위·곡선)을 고르고 그 값을 고치는 칸이다(Docs/Design/UiToolkit 53.12.7절 —
// UE SNiagaraDistributionEditor). 왼쪽 아이콘 단추로 방식을 고르고, 오른쪽에 그 방식의 칸이 놓인다.
// 방식을 바꾸면 값을 옮긴다(상수 → 범위는 두 끝이 같은 값).
//
// 값은 DistributionSource로 빌린다. 소스를 부수기 전에 SetSource(nullptr)를 부른다. 밖에서 소스를
// 바꿔도 다음 프레임에 스스로 알아챈다. 편집마다 EditListener가 한 묶음을 받는다.
//
// 스레드: UI 스레드 전용이다.
//
// 사용 예:
//   auto box = SharedPtr<DistributionValueBox>::TryMake(allocator, allocator, shaper, platform);
//   (void)box.Value()->Initialize({.listener = &history});
//   box.Value()->SetOnEditCurve(Delegate<void(uint32)>::CreateLambda(
//       [&](uint32 channel) noexcept { curveEditor.Show(source.Curve(channel)); }));
//   (void)box.Value()->SetSource(&source);
class ROCKS_TOOLELEMENTS_API DistributionValueBox final : public StackPanel {
    ROCKS_UI_ELEMENT(DistributionValueBox, StackPanel)

public:
    struct Args {
        // 0이면 작은 글자 크기다.
        float fontSize = 0;
        // 숫자 칸이 받는 범위다. 비우면 제한하지 않는다.
        Optional<double> minimum{};
        Optional<double> maximum{};
        // 끌 때 맞추는 간격이다. 0이면 맞추지 않는다.
        double delta = 0;
        NumericUnitOptions units{};
        // 색 그라데이션이 보이는 시간이다. 이 밖에 키가 있으면 거기까지 넓힌다.
        Interval<double> gradientTime{0, 1};
        // 아래 셋은 상자보다 오래 살아야 한다. 모두 null이어도 된다.
        EditListener* listener = nullptr;
        // 색 고르기 창의 테마·최근 색이다.
        ColorThemeStore* themes = nullptr;
        // DistributionForm::Custom 방식의 이름과 내용이다. null이면 그 방식은 메뉴에 나오지 않는다.
        DistributionCustomContent* custom = nullptr;
    };

    using EditCurveHandler = Delegate<void(uint32 channel)>;

    DistributionValueBox(Allocator& allocator, SharedPtr<TextShaper> shaper,
                         Platform platform) noexcept;
    ~DistributionValueBox() noexcept override;

    // 한 번만 부른다(AlreadyExists). 셰이퍼가 없거나, 글꼴 크기·delta가 음수·비유한이거나, 범위가
    // 뒤집혔거나, 시간 범위가 비었으면 InvalidArgument다.
    Result<void> Initialize(const Args& args) noexcept;

    // 고칠 값을 바꾼다. 진행하던 편집은 취소한다. null이면 비운다. 실패하면 빈 상자가 된다. 오류:
    // Initialize 전 NotReady, 채널 수가 범위 밖이거나 Color인데 채널이 셋보다 적으면
    // InvalidArgument, 할당 실패.
    Result<void> SetSource(DistributionSource* source) noexcept;
    // 곡선 미리보기를 누르면 불린다. 곡선을 고치는 화면은 쓰는 쪽이 연다. 묶지 않으면 미리보기
    // 단추가 꺼진다.
    void SetOnEditCurve(EditCurveHandler&& handler) noexcept;

    // 방식을 바꾸고 값을 옮긴다(편집 묶음 하나). 이미 그 방식이면 아무것도 하지 않는다. 실패하면 앞
    // 방식과 값으로 되돌린다. 오류: 소스가 없으면 NotReady, 읽기 전용이거나 목록에 없는 방식이면
    // Unsupported, 소스의 쓰기 오류.
    Result<void> SelectMode(const DistributionMode& mode) noexcept;
    // 소스가 바뀌었는지 지금 확인한다(보통은 프레임마다 스스로 한다).
    void Refresh() noexcept;
    // 숫자 칸을 끌거나 색 고르기 창으로 고치는 중인지다.
    bool IsEditing() const noexcept;

    // 지금 방식의 칸이다. 그 방식에 없는 칸이면 null이고, 방식이나 소스가 바뀌면 새로 만든다.
    ComboButton* ModeButton() const noexcept;
    NumericEntryBox* ValueField(uint32 channel, DistributionEnd end) const noexcept;
    ColorPickerButton* ColorField(DistributionEnd end) const noexcept;
    CurvePreview* Preview(uint32 channel) const noexcept;
    GradientEditor* Gradient() const noexcept;

    Result<void> Arrange(const Geometry& geometry) noexcept override;

protected:
    void ApplyStyles(const UiHostServices& host) noexcept override;

private:
    // 끌기나 색 고르기 창에서 이어지는 편집 하나다.
    struct LiveEdit {
        // 편집이 시작됐다.
        bool active = false;
        // 값을 바꿔 편집 묶음이 열렸다.
        bool open = false;
        DistributionEnd end = DistributionEnd::Minimum;
        double start[MaxDistributionChannels] = {};
    };

    void StartPolling() noexcept;
    void Sync() noexcept;
    // 지금 방식의 칸을 새로 만든다. 실패하면 칸이 없는 상자다.
    Result<void> Rebuild() noexcept;
    void ReleaseParts() noexcept;
    void ShowValues() noexcept;
    Result<void> ShowModeButton() noexcept;
    void ApplySpacing() noexcept;

    Result<UniquePtr<DistributionParts>> MakeParts(const DistributionMode& mode) noexcept;
    Result<void> AddEnd(DistributionParts& parts, DistributionEnd end) noexcept;
    Result<SharedPtr<Element>> MakeNumber(DistributionParts& parts, DistributionEnd end) noexcept;
    Result<SharedPtr<Element>> MakeVector(DistributionParts& parts, DistributionEnd end) noexcept;
    Result<SharedPtr<Element>> MakeColor(DistributionParts& parts, DistributionEnd end) noexcept;
    Result<void> SetUpField(NumericEntryBox& field) const noexcept;
    Result<void> AddPreviews(DistributionParts& parts) noexcept;
    Result<void> AddGradient(DistributionParts& parts) noexcept;
    // 그라데이션이 보일 시간이다. args_.gradientTime 밖의 키까지 넓힌다.
    Result<Interval<double>> GradientTime() noexcept;
    void FitGradientTime() noexcept;
    Result<SharedPtr<Element>> MakeMenu() noexcept;

    uint32 StoredChannels() const noexcept;
    void BeginLive(DistributionEnd end) noexcept;
    void WriteLive(Span<const double> values) noexcept;
    void WriteLive(uint32 channel, double value) noexcept;
    void FinishLive(bool keep) noexcept;
    // 확정한 숫자 하나를 쓴다. 보이는 자릿수에서 같으면 쓰지 않는다.
    void CommitNumber(uint32 channel, DistributionEnd end, double value) noexcept;
    void WriteColor(DistributionEnd end, const LinearColor& color) noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    Platform platform_;
    Args args_;
    bool initialized_ = false;
    DistributionSource* source_ = nullptr;
    EditCurveHandler onEditCurve_;
    SharedPtr<ComboButton> modeButton_;
    SharedPtr<Frame> modeIcon_;
    UniquePtr<DistributionParts> parts_;
    SharedPtr<UiTimer> poll_;
    uint64 revision_ = 0;
    // 칸을 만들 때의 방식과 읽기 전용이다.
    DistributionMode shownMode_;
    bool shownReadOnly_ = false;
    LiveEdit live_;
    float labelGap_ = 0;
    float endGap_ = 0;
    float rowGap_ = 0;
};

} // namespace rocks::ui
