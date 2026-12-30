#pragma once

#include "AnimationTimelineOptions.h"

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Math/Interval.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Time/FrameRate.h>
#include <ToolElements/Time/TrackItem.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class ComboButton;
class EditListener;
class MenuBuilder;
class SearchBox;
class SizeBox;
class SpinBox;
class Splitter;
class TextShaper;
class TimeRuler;
class TimeScale;
class TrackLaneView;
class UiTimer;
enum class EditChange : uint8;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationTimelinePreferences;
class AnimationTimelineRowList;
class AnimationTimelineRowSource;
class AnimationTimelineTrackArea;

// 줄 이름과 트랙을 나란히 보이는 화면이다(Docs/Design/AnimationComposition 13.14.5절 — UE
// SAnimTimeline). 왼쪽에 찾기 칸, 현재 시간, 줄 이름이 있고 오른쪽에 눈금과 트랙이 있다. 아래의
// Options 단추가 붙을 곳과 시간의 표시를 고른다. 무엇을 편집하는지는 모른다.
//
// 사용 예(컴포지션 창):
//   auto view = SharedPtr<AnimationTimelineView>::TryMake(allocator, allocator);
//   view.Value()->SetOnOptionsChanged(...);    // 소스에 붙을 곳과 표시를 준다
//   (void)view.Value()->Initialize({.source = &rows, .listener = &rows, .shaper = shaper,
//                                   .platform = platform, .preferences = &preferences});
//   view.Value()->SetTimeline(length, rate);   // 프레임마다. 바뀌지 않았으면 싸다
//   view.Value()->Release();                   // 소스가 사라지기 전에
//
// 스레드: UI 스레드 전용이다.
class AnimationTimelineView final : public ui::StackPanel {
    ROCKS_UI_ELEMENT(AnimationTimelineView, ui::StackPanel)

public:
    struct Args {
        // 화면보다 오래 살거나 그 전에 Release를 부른다. listener와 preferences도 같다.
        AnimationTimelineRowSource* source = nullptr;
        // 트랙의 편집 묶음을 듣는 곳이다. null이면 알리지 않는다.
        ui::EditListener* listener = nullptr;
        SharedPtr<ui::TextShaper> shaper{};
        // 글자 칸의 클립보드다.
        ui::Platform platform{};
        AnimationTimelinePreferences* preferences = nullptr;
    };

    using OptionsHandler = Delegate<void(const AnimationTimelineOptions&)>;
    // evaluate가 거짓이면 눈금만 옮긴 것이다(가운데 단추). 자세는 그대로 둔다.
    using TimeHandler = Delegate<void(double time, bool evaluate)>;

    explicit AnimationTimelineView(Allocator& allocator) noexcept;
    ~AnimationTimelineView() noexcept override;

    // 한 번만 부른다(AlreadyExists). 오류: 재료가 모자람 InvalidArgument, 할당 실패, 요소 만들기의
    // 오류.
    Result<void> Initialize(Args&& args) noexcept;
    // 열린 메뉴를 닫고 끌기를 취소하고 소스와 설정을 놓는다. 소스와 listener가 살아 있을 때 부른다.
    // 여러 번 불러도 된다.
    void Release() noexcept;

    // 재생 범위(0부터 length초)와 프레임 속도다. 같으면 아무 일도 하지 않는다. 처음 부를 때와
    // 길이가 0에서 늘어날 때 전체가 보이게 맞춘다. 현재 시간이 끝을 넘으면 끝으로 온다.
    // 비유한이거나 음수인 length는 0으로 본다.
    void SetTimeline(double length, const Optional<FrameRate>& rate) noexcept;
    double Length() const noexcept;

    // 현재 시간이다(0과 길이 사이).
    double CurrentTime() const noexcept;
    void SetCurrentTime(double time) noexcept;
    // 사용자가 현재 시간을 옮겼을 때다. 길이가 줄어 잘린 시간은 알리지 않는다.
    void SetOnTimeChanged(TimeHandler&& handler) noexcept;
    // 고른 표시와 붙을 곳이 바뀌었을 때다. 다른 창이나 Editor Preferences가 바꾼 것도 알린다.
    // Initialize가 처음 값으로 한 번 부르므로 그 전에 준다.
    void SetOnOptionsChanged(OptionsHandler&& handler) noexcept;

    // 다른 탭에 놓을 눈금 줄이다. 이 화면의 눈금과 같은 시간을 보이고, 긁으면 이 화면의 눈금을 긁은
    // 것과 같다. 아래의 화면은 SharedScale을 함께 보고 너비가 같아야 한다. Release 뒤에는 긁어도
    // 알리지 않는다. 오류: Initialize 전이거나 Release 뒤 NotReady, 할당 실패.
    //
    // 사용 예(Curve Editor):
    //   auto ruler = timeline.MakeRuler();
    //   (void)curves->SetTimeScale(timeline.SharedScale());
    Result<SharedPtr<ui::TimeRuler>> MakeRuler() noexcept;

    // 사용자가 눈금을 긁는 중인지다. MakeRuler의 것도 센다. 그동안에는 재생의 시간을 주지 않는다.
    bool IsScrubbing() const noexcept;
    // 아래 줄의 Options 왼쪽을 채운다(예: 재생 줄). null이면 비운다. Initialize 뒤에 부른다. 오류:
    // Initialize 전 NotReady, 할당 실패.
    Result<void> SetFooter(const SharedPtr<ui::Element>& footer) noexcept;

    // 전체 길이에 양쪽의 여유를 두고 맞춘다. 길이가 0이면 0–1초다.
    void ZoomToFit() noexcept;
    // range(초)에 같은 여유를 두고 맞춘다. 길이가 없거나 비유한이면 아무 일도 하지 않는다.
    void ZoomTo(const Interval<double>& range) noexcept;
    // time이 보이는 범위 밖이면 가운데로 옮긴다. 확대는 그대로다.
    void RevealTime(double time) noexcept;
    // 가려진 줄이면 다 보이게 넘긴다. 줄이 화면보다 높으면 위를 맞춘다.
    void RevealLane(usize lane) noexcept;
    // 마지막에 누른 이름의 줄이다. 그 뒤에 트랙을 눌렀거나 번호가 없는 줄이면 None이다.
    ui::TrackItemId PressedRow() const noexcept;
    // 이름이든 트랙이든 마지막에 누른 줄이다. 번호가 없는 줄이나 줄 밖이면 None이다. 없어진 줄의
    // 번호일 수 있다.
    ui::TrackItemId LastPressedRow() const noexcept;
    // PressedRow의 줄이 지금 보이고 이름을 고칠 수 있는지다.
    bool CanRenamePressedRow() const noexcept;
    // 줄을 보이고 다음 Update에서 이름의 칸을 연다. 그 사이에 메뉴가 닫히고 새 줄이 생긴다. 고칠 수
    // 없는 줄이면 줄만 보인다.
    void RenameRow(ui::TrackItemId row, uint32 user = 0) noexcept;
    // 찾기 칸을 비우고 바로 거르기를 푼다.
    void ClearFilter() noexcept;

    // 메뉴에 붙을 곳과 시간의 표시를 더한다. 메뉴는 이 화면이 사는 동안만 연다.
    void FillOptionsMenu(ui::MenuBuilder& menu) noexcept;
    // 커브 줄의 메뉴에 커브의 표시를 더한다. 묶음은 부르는 쪽이 연다. 메뉴는 이 화면이 사는
    // 동안만 연다.
    void FillCurveOptions(ui::MenuBuilder& menu) noexcept;
    // Timing 줄의 메뉴를 채운다: 번호를 보일 종류와, 다른 줄에도 번호를 보일지다. 메뉴는 이 화면이
    // 사는 동안만 연다.
    void FillTimingOptions(ui::MenuBuilder& menu) noexcept;

    // 설정과 소스의 바뀜을 지금 읽는다. 보통은 프레임마다 스스로 한다.
    void Update() noexcept;

    // Initialize가 성공한 뒤에만 부른다.
    ui::TrackLaneView& Lanes() const noexcept;
    ui::TimeScale& Scale() const noexcept;
    const SharedPtr<ui::TimeScale>& SharedScale() const noexcept {
        return scale_;
    }

    // 트랙을 감싼 요소다. 편집기의 키, 메뉴, 끌어 놓기를 단다. Release가 뗀다.
    AnimationTimelineTrackArea& TrackArea() const noexcept;

    // ---- 시험 ----

    ui::TimeRuler* Ruler() const noexcept {
        return ruler_.Get();
    }

    AnimationTimelineRowList* Rows() const noexcept {
        return rows_.Get();
    }

    ui::SearchBox* Search() const noexcept {
        return search_.Get();
    }

    ui::SpinBox* TimeBox() const noexcept {
        return time_.Get();
    }

    ui::ComboButton* OptionsButton() const noexcept {
        return options_.Get();
    }

    ui::Splitter* Columns() const noexcept {
        return columns_.Get();
    }

    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    Result<SharedPtr<ui::Element>> MakeNames() noexcept;
    Result<SharedPtr<ui::Element>> MakeTimeBox() noexcept;
    Result<SharedPtr<ui::Element>> MakeTracks() noexcept;
    Result<SharedPtr<ui::Element>> MakeOptionsButton() noexcept;
    Result<SharedPtr<ui::Element>> MakeOptionsMenu() noexcept;

    void StartWatching() noexcept;
    void ApplyOptions(const AnimationTimelineOptions& options) noexcept;
    Result<void> ApplyFormat() noexcept;
    void OnScrub(double time, ui::EditChange change, bool evaluate) noexcept;
    void OnTimeTyped(double value) noexcept;
    void MoveTime(double time) noexcept;
    void ShowTime() noexcept;
    void OpenPendingName() noexcept;
    // 현재 시간 칸에 치거나 끄는 중인지다.
    bool IsUsingTimeBox() const noexcept;

    bool ShowsFrames() const noexcept;
    // 현재 시간 칸의 값과 초 사이를 바꾼다. 프레임이면 칸의 값이 프레임 번호다.
    double ToBoxValue(double seconds) const noexcept;
    double ToSeconds(double boxValue) const noexcept;

    Allocator& allocator_;
    Args args_{};
    TimeHandler onTimeChanged_;
    OptionsHandler onOptionsChanged_;

    SharedPtr<ui::TimeScale> scale_;
    SharedPtr<ui::Splitter> columns_;
    SharedPtr<ui::SearchBox> search_;
    SharedPtr<ui::SpinBox> time_;
    SharedPtr<AnimationTimelineRowList> rows_;
    SharedPtr<ui::TimeRuler> ruler_;
    // ruler_와 MakeRuler로 만든 것이다.
    Array<SharedPtr<ui::TimeRuler>> rulers_;
    SharedPtr<ui::TrackLaneView> lanes_;
    SharedPtr<AnimationTimelineTrackArea> area_;
    SharedPtr<ui::ComboButton> options_;
    // SetFooter의 자리다.
    SharedPtr<ui::SizeBox> footerPlace_;
    SharedPtr<ui::Element> footer_;
    SharedPtr<ui::UiTimer> timer_;

    AnimationTimelineOptions shownOptions_{};
    Optional<FrameRate> rate_{};
    // 다음 Update에서 이름의 칸을 열 줄이다.
    ui::TrackItemId renamedRow_ = ui::TrackItemId::None;
    uint32 renameUser_ = 0;
    double length_ = 0.0;
    bool hasTimeline_ = false;
    // 칸에 보이는 시간이다.
    Optional<double> shownTime_{};
    // 칸의 값이다. 칸을 거치기만 한 것과 친 것을 가린다. 재생하는 동안에는 지금 시간과 다르다.
    Optional<double> boxValue_{};
};

} // namespace rocks::editor
