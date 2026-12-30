#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AudioInspectorModel.h"

#include "AudioInspectorText.h"

#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <ToolElements/Filtering/TextFilterCompare.h>

namespace rocks::editor {

namespace {

// 거르기가 보는 줄이다. 낱말은 이름, 분류, Actor, 컴포넌트에서 찾고 `State=Virtual`처럼 열을 고를
// 수 있다(상태 이름은 언어와 상관없이 영어다).
class RowFilterTarget final : public ui::TextFilterTarget {
public:
    explicit RowFilterTarget(const AudioInspectorRow& row) noexcept : row_(row) {
    }

    bool TestText(StringView value, ui::TextFilterTextMode mode) const noexcept override {
        return ui::TextFilterCompareText(row_.name.View(), value, mode) ||
               ui::TextFilterCompareText(row_.category.View(), value, mode) ||
               ui::TextFilterCompareText(row_.actor.View(), value, mode) ||
               ui::TextFilterCompareText(row_.component.View(), value, mode);
    }

    bool TestKey(StringView key, StringView value, ui::TextFilterComparison comparison,
                 ui::TextFilterTextMode mode) const noexcept override {
        StringView field;
        if (EqualsIgnoringAsciiCase(key, "Name")) {
            field = row_.name.View();
        } else if (EqualsIgnoringAsciiCase(key, "Category")) {
            field = row_.category.View();
        } else if (EqualsIgnoringAsciiCase(key, "Actor")) {
            field = row_.actor.View();
        } else if (EqualsIgnoringAsciiCase(key, "Component")) {
            field = row_.component.View();
        } else if (EqualsIgnoringAsciiCase(key, "State")) {
            field = AudioInspectorStateText(row_).Source();
        } else {
            return false;
        }

        return ui::TextFilterCompareValue(field, value, comparison, mode);
    }

private:
    const AudioInspectorRow& row_;
};

// 수로 견주는 열의 값이다. 뜻이 없는 값은 가장 작게 둔다.
double SortValue(const AudioInspectorRow& row, AudioInspectorColumn column) noexcept {
    const AudioPlaybackSnapshot& playback = row.playback;
    switch (column) {
    case AudioInspectorColumn::State:
        return row.ended ? 256.0 : static_cast<double>(playback.activity);
    case AudioInspectorColumn::Priority:
        return playback.priority;
    case AudioInspectorColumn::Distance:
        return playback.positioned ? playback.distance : -1.0;
    case AudioInspectorColumn::DistanceAttenuation:
        return playback.attenuated ? playback.attenuation : -1.0;
    case AudioInspectorColumn::Amplitude:
        return playback.peak;
    case AudioInspectorColumn::Volume:
        return playback.volume;
    case AudioInspectorColumn::LowPass:
        return playback.lowPassHz;
    case AudioInspectorColumn::HighPass:
        return playback.highPassHz;
    case AudioInspectorColumn::Pitch:
        return playback.pitch;
    case AudioInspectorColumn::PlayOrder:
    case AudioInspectorColumn::Mute:
    case AudioInspectorColumn::Solo:
    case AudioInspectorColumn::Name:
    case AudioInspectorColumn::Category:
    case AudioInspectorColumn::Actor:
    case AudioInspectorColumn::Component:
        break;
    }

    // 순번은 double이 정확히 담는 범위(2^53)를 넘지 않는다.
    return static_cast<double>(playback.order);
}

const String* SortText(const AudioInspectorRow& row, AudioInspectorColumn column) noexcept {
    switch (column) {
    case AudioInspectorColumn::Name:
        return &row.name;
    case AudioInspectorColumn::Category:
        return &row.category;
    case AudioInspectorColumn::Actor:
        return &row.actor;
    case AudioInspectorColumn::Component:
        return &row.component;
    default:
        return nullptr;
    }
}

bool HasEnded(Span<const AudioPlaybackEnd> ends, uint64 order) noexcept {
    for (const AudioPlaybackEnd& end : ends) {
        if (end.order == order) {
            return true;
        }
    }

    return false;
}

} // namespace

AudioInspectorModel::AudioInspectorModel(Allocator& allocator) noexcept
    : allocator_(allocator), rows_(allocator), index_(allocator), visible_(allocator),
      seen_(allocator), events_(allocator), filter_(allocator) {
}

void AudioInspectorModel::Reset() noexcept {
    ClearRows();
    events_.Clear();
    timed_ = false;
}

void AudioInspectorModel::ClearRows() noexcept {
    rows_.Clear();
    index_.Clear();
    visible_.Clear();
    seen_.Clear();
    lastEnd_ = 0;
    fresh_ = true;
}

Result<void> AudioInspectorModel::Update(Span<const AudioPlaybackSnapshot> playbacks,
                                         Span<const AudioPlaybackEnd> ends, double seconds,
                                         AudioInspectorNames& names) noexcept {
    if (!timed_) {
        startSeconds_ = seconds;
        timed_ = true;
    }

    if (fresh_ && !ends.IsEmpty()) {
        lastEnd_ = ends[ends.Size() - 1].serial;
    }

    const bool applied = ApplySnapshots(playbacks, ends, seconds, names);
    const bool ended = ApplyEnds(ends, seconds, names);
    // 끝을 받은 뒤에 본다. 까닭을 아는 줄이 그냥 사라진 것으로 적히지 않게 한다. 다 받지 못했으면
    // 다음에 본다.
    const usize known = applied && ended ? rows_.Size() : 0;
    for (usize index = 0; index < known; ++index) {
        if (!seen_[index] && !rows_[index].ended) {
            EndRow(rows_[index], PlaybackEndReason::None, seconds);
        }
    }

    fresh_ = false;
    RemoveExpired(seconds);
    return RebuildVisible() && applied && ended ? Result<void>::Success()
                                                : Result<void>::Failure(ErrorCode::OutOfMemory);
}

bool AudioInspectorModel::ApplySnapshots(Span<const AudioPlaybackSnapshot> playbacks,
                                         Span<const AudioPlaybackEnd> ends, double seconds,
                                         AudioInspectorNames& names) noexcept {
    seen_.Clear();
    if (!seen_.TryResize(rows_.Size())) {
        // 이번에는 고치지 않는다.
        seen_.Clear();
        return false;
    }

    bool complete = true;
    for (const AudioPlaybackSnapshot& playback : playbacks) {
        AudioInspectorRow* row = FindRow(playback.order);
        if (row == nullptr) {
            // 엔진이 멈춰 있으면 마지막 스냅숏에 끝난 재생이 남는다.
            if (HasEnded(ends, playback.order)) {
                continue;
            }

            row = AddRow(playback, names);
            if (row == nullptr) {
                complete = false;
                continue;
            }

            if (!fresh_) {
                AddEvent(*row, AudioInspectorEventKind::Requested, seconds);
                RecordChange(*row, AudioPlaybackSnapshot{}, seconds);
            }
        } else if (row->ended && row->reason != PlaybackEndReason::None) {
            continue;
        } else {
            row->ended = false;
            const AudioPlaybackSnapshot before = row->playback;
            row->playback = playback;
            RecordChange(*row, before, seconds);
        }

        row->started = row->started || playback.activity == PlaybackActivity::Playing;
        seen_[static_cast<usize>(row - rows_.Data())] = true;
    }

    return complete;
}

bool AudioInspectorModel::ApplyEnds(Span<const AudioPlaybackEnd> ends, double seconds,
                                    AudioInspectorNames& names) noexcept {
    for (const AudioPlaybackEnd& end : ends) {
        if (end.serial <= lastEnd_) {
            continue;
        }

        AudioInspectorRow* row = FindRow(end.order);
        if (row == nullptr) {
            // 스냅숏 사이에서 시작하고 끝났다.
            AudioPlaybackSnapshot playback;
            playback.handle = end.handle;
            playback.asset = end.asset;
            playback.scene = end.scene;
            playback.order = end.order;
            playback.component = end.component;
            row = AddRow(playback, names);
            if (row == nullptr) {
                // 이 끝부터 다음에 다시 넣는다.
                return false;
            }

            AddEvent(*row, AudioInspectorEventKind::Requested, seconds);
        }

        if (!row->ended) {
            EndRow(*row, end.reason, seconds);
        }

        lastEnd_ = end.serial;
    }

    return true;
}

void AudioInspectorModel::EndRow(AudioInspectorRow& row, PlaybackEndReason reason,
                                 double seconds) noexcept {
    row.ended = true;
    row.reason = reason;
    row.endedAt = seconds;
    row.playback.peak = 0.0f;
    AddEvent(row, AudioInspectorEventKind::Ended, seconds, reason);
}

void AudioInspectorModel::RecordChange(const AudioInspectorRow& row,
                                       const AudioPlaybackSnapshot& before,
                                       double seconds) noexcept {
    const AudioPlaybackSnapshot& now = row.playback;
    if (now.activity != before.activity) {
        switch (now.activity) {
        case PlaybackActivity::Waiting:
            break;
        case PlaybackActivity::Playing:
            AddEvent(row,
                     row.started ? AudioInspectorEventKind::Resumed
                                 : AudioInspectorEventKind::Started,
                     seconds);
            break;
        case PlaybackActivity::Voiceless:
            AddEvent(row, AudioInspectorEventKind::VoiceLost, seconds);
            break;
        case PlaybackActivity::Virtual:
            AddEvent(row, AudioInspectorEventKind::Virtualized, seconds);
            break;
        case PlaybackActivity::Stopping:
            AddEvent(row, AudioInspectorEventKind::Stopping, seconds);
            break;
        }
    }

    if (now.paused != before.paused) {
        AddEvent(row,
                 now.paused ? AudioInspectorEventKind::Paused : AudioInspectorEventKind::Unpaused,
                 seconds);
    }
}

void AudioInspectorModel::AddEvent(const AudioInspectorRow& row, AudioInspectorEventKind kind,
                                   double seconds, PlaybackEndReason reason) noexcept {
    if (events_.Size() >= MaxEvents) {
        (void)events_.TryRemoveAt(0, MaxEvents / 2);
    }

    AudioInspectorEvent event(allocator_);
    event.serial = nextEvent_;
    event.time = seconds;
    event.order = row.Key();
    event.kind = kind;
    event.reason = reason;
    // 줄은 곧 사라지므로 이름을 옮겨 적는다. 할당에 실패하면 그 칸이 빈다.
    (void)event.name.TryAssign(row.name.View());
    (void)event.category.TryAssign(row.category.View());
    (void)event.actor.TryAssign(row.actor.View());
    // 화면이 번호로 자리를 찾으므로 넣은 것만 센다.
    if (events_.TryPushBack(Move(event))) {
        ++nextEvent_;
    }
}

void AudioInspectorModel::ClearEvents() noexcept {
    events_.Clear();
}

AudioInspectorRow* AudioInspectorModel::FindRow(uint64 order) noexcept {
    const uint32* index = index_.Find(order);
    return index != nullptr ? &rows_[*index] : nullptr;
}

const AudioInspectorRow* AudioInspectorModel::Find(uint64 key) const noexcept {
    const uint32* index = index_.Find(key);
    return index != nullptr ? &rows_[*index] : nullptr;
}

AudioInspectorRow* AudioInspectorModel::AddRow(const AudioPlaybackSnapshot& playback,
                                               AudioInspectorNames& names) noexcept {
    AudioInspectorRow row(allocator_);
    row.playback = playback;
    names.AssetName(playback.asset, row.name);
    if (playback.category != AssetId{}) {
        names.AssetName(playback.category, row.category);
    }

    if (!playback.component.IsNull()) {
        names.OwnerNames(playback.component, row.actor, row.component);
    }

    const auto index = static_cast<uint32>(rows_.Size());
    if (!rows_.TryPushBack(Move(row))) {
        return nullptr;
    }

    if (!index_.Insert(playback.order, index) || !seen_.TryPushBack(true)) {
        (void)index_.Erase(playback.order);
        (void)rows_.TryPopBack();
        return nullptr;
    }

    return &rows_[index];
}

void AudioInspectorModel::RemoveExpired(double seconds) noexcept {
    for (usize index = rows_.Size(); index > 0; --index) {
        const AudioInspectorRow& row = rows_[index - 1];
        if (!row.ended || seconds - row.endedAt < retainSeconds_) {
            continue;
        }

        (void)index_.Erase(row.Key());
        (void)rows_.TryRemoveAtSwap(index - 1);
        // 끝에 있던 줄이 이 자리로 왔다.
        if (index - 1 < rows_.Size()) {
            uint32* moved = index_.Find(rows_[index - 1].Key());
            if (moved != nullptr) {
                *moved = static_cast<uint32>(index - 1);
            }
        }
    }
}

void AudioInspectorModel::SetRetainSeconds(double seconds) noexcept {
    retainSeconds_ = seconds > 0.0 ? seconds : 0.0;
}

void AudioInspectorModel::SetSort(AudioInspectorColumn column, bool descending) noexcept {
    sortColumn_ = column;
    sortDescending_ = descending;
    (void)RebuildVisible();
}

Result<void> AudioInspectorModel::SetFilter(StringView text) noexcept {
    auto parsed = filter_.Parse(text);
    (void)RebuildVisible();
    return parsed;
}

void AudioInspectorModel::SetStates(uint32 states) noexcept {
    states_ = states;
    (void)RebuildVisible();
}

bool AudioInspectorModel::Shows(const AudioInspectorRow& row) const noexcept {
    const uint32 state =
        row.ended ? AudioInspectorEndedState : AudioInspectorStateBit(row.playback.activity);
    return (states_ & state) != 0 && filter_.Matches(RowFilterTarget(row));
}

bool AudioInspectorModel::Before(const AudioInspectorRow& left,
                                 const AudioInspectorRow& right) const noexcept {
    int order = 0;
    if (const String* text = SortText(left, sortColumn_); text != nullptr) {
        order = CompareIgnoringAsciiCase(text->View(), SortText(right, sortColumn_)->View());
    } else {
        const double a = SortValue(left, sortColumn_);
        const double b = SortValue(right, sortColumn_);
        order = a < b ? -1 : (b < a ? 1 : 0);
    }

    // 값이 같으면 재생한 차례다. 값이 흔들려도 같은 값끼리는 자리를 바꾸지 않는다.
    if (order == 0) {
        return left.Key() < right.Key();
    }

    return sortDescending_ ? order > 0 : order < 0;
}

bool AudioInspectorModel::RebuildVisible() noexcept {
    visible_.Clear();
    if (!visible_.TryReserve(rows_.Size())) {
        return false;
    }

    for (usize index = 0; index < rows_.Size(); ++index) {
        if (Shows(rows_[index])) {
            (void)visible_.TryPushBack(static_cast<uint32>(index));
        }
    }

    algo::Sort(visible_.View(), [this](uint32 left, uint32 right) noexcept {
        return Before(rows_[left], rows_[right]);
    });
    return true;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
