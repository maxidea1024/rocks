#pragma once

#include "AudioInspectorColumn.h"
#include "AudioInspectorNames.h"

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Text/String.h>
#include <EngineAudio/AudioInspection.h>
#include <ToolElements/Filtering/TextFilterExpression.h>

namespace rocks::editor {

// 재생 하나의 줄이다. key는 그 엔진의 재생 순번이라 다시 쓰이지 않는다.
struct AudioInspectorRow {
    explicit AudioInspectorRow(Allocator& allocator) noexcept
        : name(allocator), category(allocator), actor(allocator), component(allocator) {
    }

    uint64 Key() const noexcept {
        return playback.order;
    }

    // 끝난 줄은 마지막에 본 값이다.
    AudioPlaybackSnapshot playback;
    // 한 번이라도 소리가 났다.
    bool started = false;
    bool ended = false;
    // 끝난 까닭이다. 끝을 받지 못하고 사라졌으면(월드가 끝남) None이다.
    PlaybackEndReason reason = PlaybackEndReason::None;
    double endedAt = 0.0;
    String name;
    String category;
    String actor;
    String component;
};

// 이벤트 기록의 종류다.
enum class AudioInspectorEventKind : uint8 {
    // 재생을 요청했다.
    Requested,
    // 소리가 나기 시작했다.
    Started,
    Virtualized,
    // voice를 얻지 못하거나 빼앗겼다.
    VoiceLost,
    // 가상이거나 voice가 없다가 다시 들린다.
    Resumed,
    Paused,
    Unpaused,
    // 멈추라는 요청을 받았다(fade 중).
    Stopping,
    Ended
};

struct AudioInspectorEvent {
    explicit AudioInspectorEvent(Allocator& allocator) noexcept
        : name(allocator), category(allocator), actor(allocator) {
    }

    // 1부터 1씩 커진다(줄의 키).
    uint64 serial = 0;
    double time = 0.0;
    uint64 order = 0;
    AudioInspectorEventKind kind = AudioInspectorEventKind::Requested;
    PlaybackEndReason reason = PlaybackEndReason::None;
    String name;
    String category;
    String actor;
};

// 상태로 거르는 bit다(PlaybackActivity의 값 자리와 끝남).
inline constexpr uint32 AudioInspectorEndedState = 1u << 8;
inline constexpr uint32 AudioInspectorAllStates = NumericLimits<uint32>::Max();

constexpr uint32 AudioInspectorStateBit(PlaybackActivity activity) noexcept {
    return 1u << static_cast<uint32>(activity);
}

// Audio Inspector의 재생 테이블과 이벤트 기록이다(Docs/Design/AudioSystem 3.61.5절). 스냅숏을 줄로
// 이어 붙이고, 끝난 줄을 잠시 남기고, 정렬하고 거른다. 화면을 모른다. UI 스레드 전용이다.
//
// 사용 예:
//   AudioInspectorModel model(allocator);
//   model.Update(audio->PlaybackSnapshots(), audio->PlaybackEnds(), seconds, names);
//   for (usize index = 0; index < model.VisibleCount(); ++index) { Draw(model.VisibleRow(index)); }
class AudioInspectorModel final {
public:
    // 이벤트 기록의 줄 수다(차면 오래된 절반을 버린다).
    static constexpr usize MaxEvents = 4096;
    static constexpr double DefaultRetainSeconds = 5.0;

    explicit AudioInspectorModel(Allocator& allocator) noexcept;

    // 다른 엔진을 보거나 다시 켰다. 줄과 이벤트를 비운다(정렬과 거르기는 둔다).
    void Reset() noexcept;
    // 같은 엔진을 잠시 보지 않다가 다시 본다. 그동안 바뀐 줄은 모르므로 줄만 비운다.
    void ClearRows() noexcept;

    // 스냅숏을 반영한다. ends는 AudioEngineSubsystem::PlaybackEnds 그대로다(본 것은 serial로
    // 거른다. Reset 뒤 처음 부를 때 이미 있던 끝은 넣지 않고, 이미 돌던 재생은 이벤트로 적지
    // 않는다). seconds는 줄어들지 않는 시각이다. 오류: 할당 실패(넣지 못한 줄과 끝은 다음에
    // 다시 넣는다).
    Result<void> Update(Span<const AudioPlaybackSnapshot> playbacks,
                        Span<const AudioPlaybackEnd> ends, double seconds,
                        AudioInspectorNames& names) noexcept;

    // 멈춘 재생을 남기는 시간이다(0 이상).
    void SetRetainSeconds(double seconds) noexcept;

    void SetSort(AudioInspectorColumn column, bool descending) noexcept;
    AudioInspectorColumn SortColumn() const noexcept {
        return sortColumn_;
    }

    bool SortDescending() const noexcept {
        return sortDescending_;
    }

    // 이름, 분류, Actor, 컴포넌트에서 찾는다. 오류: 식이 틀리면 InvalidArgument(아무 줄도 보이지
    // 않는다), 할당 실패.
    Result<void> SetFilter(StringView text) noexcept;
    // 보일 상태의 bit다(AudioInspectorStateBit, AudioInspectorEndedState).
    void SetStates(uint32 states) noexcept;
    uint32 States() const noexcept {
        return states_;
    }

    // 정렬하고 거른 줄이다. 다음 Update, 정렬, 거르기까지 유효하다.
    usize VisibleCount() const noexcept {
        return visible_.Size();
    }

    const AudioInspectorRow& VisibleRow(usize index) const noexcept {
        return rows_[visible_[index]];
    }

    usize RowCount() const noexcept {
        return rows_.Size();
    }

    // key의 줄이다(없으면 null).
    const AudioInspectorRow* Find(uint64 key) const noexcept;

    Span<const AudioInspectorEvent> Events() const noexcept {
        return events_.View();
    }

    void ClearEvents() noexcept;

    // Reset 뒤 처음 Update한 시각이다. 이벤트의 시각을 여기부터 잰다.
    double StartSeconds() const noexcept {
        return startSeconds_;
    }

private:
    AudioInspectorRow* FindRow(uint64 order) noexcept;
    // 이름을 찾아 줄을 더한다(할당에 실패하면 null).
    AudioInspectorRow* AddRow(const AudioPlaybackSnapshot& playback,
                              AudioInspectorNames& names) noexcept;
    void AddEvent(const AudioInspectorRow& row, AudioInspectorEventKind kind, double seconds,
                  PlaybackEndReason reason = PlaybackEndReason::None) noexcept;
    void RecordChange(const AudioInspectorRow& row, const AudioPlaybackSnapshot& before,
                      double seconds) noexcept;
    bool ApplySnapshots(Span<const AudioPlaybackSnapshot> playbacks,
                        Span<const AudioPlaybackEnd> ends, double seconds,
                        AudioInspectorNames& names) noexcept;
    bool ApplyEnds(Span<const AudioPlaybackEnd> ends, double seconds,
                   AudioInspectorNames& names) noexcept;
    void EndRow(AudioInspectorRow& row, PlaybackEndReason reason, double seconds) noexcept;
    void RemoveExpired(double seconds) noexcept;
    // 거짓이면 할당에 실패해 보이는 줄이 없다.
    bool RebuildVisible() noexcept;
    bool Shows(const AudioInspectorRow& row) const noexcept;
    bool Before(const AudioInspectorRow& left, const AudioInspectorRow& right) const noexcept;

    Allocator& allocator_;
    Array<AudioInspectorRow> rows_;
    // 순번 → rows_ 번호다.
    HashMap<uint64, uint32> index_;
    Array<uint32> visible_;
    // 마지막 Update에서 본 줄이다(rows_와 같은 차례).
    Array<bool> seen_;
    Array<AudioInspectorEvent> events_;
    ui::TextFilterExpression filter_;
    double retainSeconds_ = DefaultRetainSeconds;
    double startSeconds_ = 0.0;
    // Reset 뒤 Update를 불렀다.
    bool timed_ = false;
    uint64 nextEvent_ = 1;
    uint64 lastEnd_ = 0;
    // Reset 뒤 아직 Update를 부르지 않았다.
    bool fresh_ = true;
    uint32 states_ = AudioInspectorAllStates;
    AudioInspectorColumn sortColumn_ = AudioInspectorColumn::PlayOrder;
    bool sortDescending_ = false;
};

} // namespace rocks::editor
