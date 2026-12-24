#pragma once

#include <Audio/ControlModulationMath.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <ToolElements/Charts/ChartPoint.h>

namespace rocks::ui {

class TextShaper;
class XYChart;

} // namespace rocks::ui

namespace rocks::editor {

// 생성기가 내는 값을 시간에 따라 그리는 차트다(Docs/Design/AudioSystem 3.60c.5절). 창 하나가 하나를
// 쥐고 셸 프레임마다 Show를 부른다. 설정이 그대로면 할 일이 없다. UI 스레드 전용이다.
//
// 사용 예:
//   ControlGeneratorPreview preview(allocator);
//   (void)preview.Initialize(shaper);
//   preview.Show(lfo.Values(), lfo.Key(), lfo.bypass);
class ControlGeneratorPreview final {
public:
    explicit ControlGeneratorPreview(Allocator& allocator) noexcept;
    ~ControlGeneratorPreview() noexcept;

    ControlGeneratorPreview(const ControlGeneratorPreview&) = delete;
    ControlGeneratorPreview& operator=(const ControlGeneratorPreview&) = delete;

    // 차트를 만든다. 오류: 두 번 AlreadyExists, 차트 만들기의 오류.
    Result<void> Initialize(const SharedPtr<ui::TextShaper>& shaper) noexcept;

    // 이 설정의 곡선을 보인다. bypass면 1에 흐린 선을 긋고, 엔진이 받지 않는 설정이면 까닭을
    // 보인다. key는 모듈레이터의 Key다. 난수 모양이 엔진과 같은 값을 낸다. 그리지 못하면 다음에
    // 다시 한다.
    void Show(const audio::ControlLfoSettings& settings, uint64 key, bool bypass) noexcept;
    void Show(const audio::ControlAdSettings& settings, bool bypass) noexcept;

    // Initialize 뒤에만 null이 아니다.
    const SharedPtr<ui::XYChart>& Chart() const noexcept {
        return chart_;
    }

    // 지금 보이는 점이다(까닭을 보이면 비어 있다).
    Span<const ui::ChartPoint> Points() const noexcept {
        return points_.View();
    }

private:
    // build는 점을 채운다(BuildControlCurve).
    template <class Settings, class Build>
    void ShowChanged(const Settings& settings, bool bypass, Optional<Settings>& shown,
                     TextLiteral invalidText, const Build& build) noexcept;
    Result<void> Apply(bool bypass) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::XYChart> chart_;
    // 차트가 빌려 쓴다.
    Array<ui::ChartPoint> points_;
    uint64 revision_ = 0;
    LinearColor color_{};
    // 마지막으로 보인 설정이다.
    Optional<audio::ControlLfoSettings> lfo_;
    Optional<audio::ControlAdSettings> ad_;
    bool bypass_ = false;
    // 그리지 못했음을 이미 적었다. 성공하면 지운다.
    bool failureNoted_ = false;
    // 지금 보이는 길이와 세로 위 끝이다. 달라질 때만 확대한 보기를 되돌린다.
    double seconds_ = 0.0;
    double top_ = 0.0;
};

} // namespace rocks::editor
