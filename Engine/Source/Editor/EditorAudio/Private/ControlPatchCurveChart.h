#pragma once

#include <Audio/ControlModulationMath.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Localization/Loc.h>
#include <ToolElements/Charts/ChartPoint.h>

namespace rocks::ui {

class TextShaper;
class XYChart;

} // namespace rocks::ui

namespace rocks::editor {

struct ControlPatchAxis;
struct ControlPatchInputState;

// patch 입력 하나의 곡선을 그리는 차트다(Docs/Design/AudioSystem 3.65.4절). 출력 매개변수의
// 기본값에 점선을 긋는다. 셸 프레임마다 Show를 부른다. 바뀐 것이 없으면 다시 그리지 않는다. UI
// 스레드 전용이다. 차트가 이 객체를 가리키므로 옮기지 않는다.
//
// 사용 예:
//   ControlPatchCurveChart curve(allocator);
//   (void)curve.Initialize(shaper);
//   curve.Show(state);
class ControlPatchCurveChart final {
public:
    explicit ControlPatchCurveChart(Allocator& allocator) noexcept;
    ~ControlPatchCurveChart() noexcept;

    ControlPatchCurveChart(const ControlPatchCurveChart&) = delete;
    ControlPatchCurveChart& operator=(const ControlPatchCurveChart&) = delete;

    // 차트를 만든다. 오류: 두 번 AlreadyExists, 차트 만들기의 오류.
    Result<void> Initialize(const SharedPtr<ui::TextShaper>& shaper) noexcept;

    // 이 입력의 곡선을 보인다. patch가 bypass면 흐리게 하고, 엔진이 받지 않는 설정이면 까닭을
    // 보인다. 그리지 못하면 다음에 다시 한다.
    void Show(const ControlPatchInputState& state) noexcept;

    // Initialize 뒤에만 null이 아니다.
    const SharedPtr<ui::XYChart>& Chart() const noexcept {
        return chart_;
    }

    // 지금 보이는 곡선의 점이다(까닭을 보이면 비어 있다).
    Span<const ui::ChartPoint> Points() const noexcept {
        return points_.View();
    }

    // 점선의 값(정규화)이다.
    double DefaultValue() const noexcept {
        return default_[0].y;
    }

private:
    // 곡선을 보이지 못하는 까닭이다.
    enum class Problem : uint8 {
        None,
        ParameterMissing,
        ParameterOutOfRange,
        CurveMissing,
        ScalarOutOfRange,
        NoValue
    };

    static TextLiteral ProblemText(Problem problem) noexcept;
    // next_에 점을 만든다. 까닭이 있으면 next_는 비어 있다.
    Result<Problem> Build(const ControlPatchInputState& state) noexcept;
    Result<void> Update(const ControlPatchInputState& state) noexcept;
    Result<void> SetTitle(const ControlPatchInputState& state) noexcept;
    Result<void> SetPoints(bool bypass, float defaultValue) noexcept;
    Result<void> SetRange(bool clamps) noexcept;
    // 차트가 빌린 점과 이 객체를 가리키는 판독 함수를 거둔다.
    void Withdraw() noexcept;

    Allocator& allocator_;
    SharedPtr<ui::XYChart> chart_;
    // 차트가 빌려 쓴다. 다음 점은 next_에 만들어 견준다.
    Array<ui::ChartPoint> points_;
    Array<ui::ChartPoint> next_;
    ui::ChartPoint default_[2]{{0.0, 1.0}, {1.0, 1.0}};
    uint64 revision_ = 0;
    LinearColor color_{};
    LinearColor defaultColor_{};
    // 판독이 쓰는 매개변수다. 비었으면 정규화 값만 보인다.
    Optional<audio::ControlParameterValues> input_;
    Optional<audio::ControlParameterValues> output_;
    // 지금 보이는 제목을 만든 이름과 상태다. 같으면 제목을 다시 만들지 않는다.
    String titleKey_;
    String nextKey_;
    Problem problem_ = Problem::None;
    bool bypass_ = false;
    bool clamps_ = true;
    // 한 번이라도 끝까지 보였다.
    bool shown_ = false;
    // 그리지 못했음을 이미 적었다. 성공하면 지운다.
    bool failureNoted_ = false;
    // 지금 세로 범위다. 달라질 때만 확대한 보기를 되돌린다.
    double bottom_ = 0.0;
    double top_ = 0.0;
};

} // namespace rocks::editor
