#pragma once

#include "SoundPreviewPinWatch.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <EngineAudio/AudioPlayback.h>
#include <GraphView/GraphHit.h>
#include <GraphView/GraphWireActivity.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>

namespace rocks {

class NamePool;

} // namespace rocks

namespace rocks::editor {

class GraphCanvas;
class SoundGraphEditorPreferences;
class SoundPreviewPlayer;

// 연결선 크기 기록의 한 칸(초)과 칸 수다. 기록 전체가 연결선 길이에 펴진다.
inline constexpr double SoundPinHistoryStep = 1.0 / 60.0;
inline constexpr usize SoundPinHistorySize = 32;
// 이 크기의 Audio가 가장 가는 띠다. 0 dB가 가장 굵다.
inline constexpr float SoundPinQuietDecibels = -48.0f;
// 툴팁의 Audio 값을 바꾸는 간격(초)이다.
inline constexpr double SoundPinPeakInterval = 0.25;

// Audio 최대 절댓값을 띠의 크기(0에서 1)로 바꾼다.
float SoundPinSignalLevel(double peak) noexcept;

// 창의 재료다. 포인터가 가리키는 것은 Stop까지 산다.
struct SoundGraphPinValuesArgs {
    // null이면 핀 이름과 타입만 보인다(Patch 창).
    SoundPreviewPlayer* player = nullptr;
    const SoundGraphEditorPreferences* preferences = nullptr;
    SharedPtr<GraphCanvas> canvas;
    NamePool* names = nullptr;
    AssetId asset{};
};

// 재생 중인 그래프의 값을 캔버스의 연결선과 핀 툴팁에 보인다(Docs/Design/AudioSystem 3.60b.5절).
// 화면 안 연결선의 출력 핀과 포인터가 있는 핀만 감시한다.
//
// 사용 예(창):
//   (void)values->Start({.player = player, .preferences = &preferences, .canvas = canvas,
//                        .names = names, .asset = asset});
//   values->Update();    // 셸 프레임마다, 재생기 뒤에
//   values->Stop();      // 캔버스와 재생기를 놓기 전에
//
// UI 스레드 전용이다.
class SoundGraphPinValues final {
public:
    explicit SoundGraphPinValues(Allocator& allocator) noexcept;
    ~SoundGraphPinValues() noexcept;

    SoundGraphPinValues(const SoundGraphPinValues&) = delete;
    SoundGraphPinValues& operator=(const SoundGraphPinValues&) = delete;

    // 캔버스에 툴팁과 세기 처리기를 건다. 오류: 재료가 모자람 InvalidArgument, 두 번
    // AlreadyExists.
    Result<void> Start(const SoundGraphPinValuesArgs& args) noexcept;
    void Stop() noexcept;

    void Update() noexcept;

    // 재생이 끝난 뒤 지울 표시가 남았는지다. 재생 중의 프레임은 재생기가 요구한다.
    bool IsPending() const noexcept;

    // 핀 툴팁의 글이다(이름과 타입, 재생 중이면 값).
    Text DescribePin(const GraphPinRef& pin) const noexcept;

private:
    struct Track {
        SoundPreviewPin pin;
        // Audio의 number는 마지막 SoundPinPeakInterval의 최대고, triggers는 이 핀을 본 뒤의
        // 누계다.
        soundgraph::SoundGraphProbeReading reading;
        // 다음 간격에 보일 최대다.
        double peak = 0.0;
        bool hasPeak = false;
        // 아직 기록에 넣지 않은 크기다.
        float pending = 0.0f;
        bool hasPending = false;
        float history[SoundPinHistorySize] = {};
    };

    bool IsPlaying() const noexcept;
    // 감시할 핀을 정한다. 바뀌면 남는 핀의 기록을 옮긴다. 오류: 할당 실패(앞 목록 그대로).
    Result<void> UpdateTracks(bool animates) noexcept;
    // 핀의 값이 나오는 출력 핀이다. 이어지지 않은 입력이면 비었다.
    Optional<SoundPreviewPin> SourceOf(const GraphPinRef& pin) const noexcept;
    const Track* FindTrack(const SoundPreviewPin& pin) const noexcept;
    static void Sample(Track& track, const soundgraph::SoundGraphProbeReading& reading,
                       bool newPeak) noexcept;
    static void PushHistory(Track& track, usize steps) noexcept;
    GraphWireActivity ActivityOf(const nodegraph::GraphEdge& edge) const noexcept;
    void Clear() noexcept;

    SoundGraphPinValuesArgs args_{};
    Array<Track> tracks_;
    Array<Track> nextTracks_;
    Array<SoundPreviewPin> pins_;
    Array<nodegraph::GraphEdge> edges_;
    PlaybackHandle handle_;
    double historyTime_ = 0.0;
    double peakTime_ = 0.0;
    bool started_ = false;
    // 화면에 값이 남아 있다.
    bool showing_ = false;
    // 연결선에 세기를 보이는 중이다.
    bool animating_ = false;
    bool loggedFailure_ = false;
};

} // namespace rocks::editor
