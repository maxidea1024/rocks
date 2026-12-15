#pragma once

#include <Core/Text/StringView.h>

namespace rocks::ui {

// 창 프레임의 단계다(Docs/Design/UiToolkit 19.5절 — --frame-stats). SlotWait은 제출 안에서 렌더
// lane이 프레임 slot을 비울 때까지 기다린 시간이다(50.2절 — UI CPU 예산에서 뺀다).
enum class FrameStage : uint8 {
    Input,
    Layout,
    Record,
    PaintCache,
    Regions,
    Batch,
    Submit,
    SlotWait,
    Count
};

inline constexpr usize FrameStageCount = static_cast<usize>(FrameStage::Count);

// 단계별 시간을 모아 ReportInterval 프레임마다 평균을 로그로 남긴다(진단용 — 시험은 시간에 기대지
// 않는다). 꺼져 있으면 시계를 읽지 않는다. 마지막으로 끝낸 프레임의 단계별 시간은 LastFrame으로
// 읽는다(예산 측정 표본 — 50.2절).
//
// 사용 예:
//   stats.Begin();
//   RouteInput();
//   stats.Mark(FrameStage::Input);
//   ...
//   stats.EndFrame(windowIndex);
class ROCKS_UIWINDOWHOST_API FrameStats {
public:
    // 평균을 내는 프레임 수다.
    static constexpr uint32 ReportInterval = 60;

    void SetEnabled(bool enabled) noexcept;
    bool IsEnabled() const noexcept;
    // 평균 로그를 남길지다(기본 참). 끄면 값만 모은다(예산 측정은 로그 비용을 프레임에 섞지
    // 않는다).
    void SetLogging(bool logging) noexcept;
    // 프레임 측정을 시작한다(다음 Mark의 기준 시각).
    void Begin() noexcept;
    // 직전 표시부터 지금까지를 stage에 더한다.
    void Mark(FrameStage stage) noexcept;
    // 이번 프레임 from 단계의 시간 가운데 milliseconds만큼을 to 단계로 옮긴다(from에 있는 시간보다
    // 많으면 있는 만큼만 — 제출 안의 slot 대기를 SlotWait으로 가른다). 측정 중이 아니면 무시한다.
    void Reassign(FrameStage from, FrameStage to, double milliseconds) noexcept;
    // hit 후보 수(영역 지도 입력 크기)를 기록한다(구간 최대).
    void NoteCandidates(usize count) noexcept;
    // 프레임 하나를 끝낸다. 구간이 차면 로그를 남기고 비운다. 창 프레임(입력~batch 단계)은 "Window
    // <index>"로, 제출만 잰 기록(모든 창을 한 번에 — Submit·SlotWait 단계)은 "Submit"으로 남는다.
    // 재지 않은 단계는 적지 않는다.
    void EndFrame(uint32 index) noexcept;
    // 마지막으로 끝낸 프레임의 stage 시간(ms)이다. 재지 않은 단계는 0이다.
    double LastFrame(FrameStage stage) const noexcept;
    // 지금까지 끝낸 프레임 수다(켠 뒤부터 — 표본을 모으는 쪽이 이번 걸음에 프레임을 끝냈는지 본다).
    uint64 CompletedFrames() const noexcept;

private:
    double stages_[FrameStageCount]{};
    double current_[FrameStageCount]{};
    double lastFrame_[FrameStageCount]{};
    double last_ = 0;
    uint64 completed_ = 0;
    uint32 frames_ = 0;
    usize candidates_ = 0;
    // 이번 구간에 Mark한 단계의 비트다(제출 기록과 창 기록의 로그 형식을 가른다).
    uint32 marked_ = 0;
    bool enabled_ = false;
    bool logging_ = true;
    bool running_ = false;
};

} // namespace rocks::ui
