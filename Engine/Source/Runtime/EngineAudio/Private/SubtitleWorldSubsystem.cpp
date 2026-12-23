#include <EngineAudio/SubtitleWorldSubsystem.h>

#include "AudioEngineSettingsInternal.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Engine/Engine.h>
#include <EngineAudio/AudioEngineSubsystem.h>
#include <EngineAudio/AudioWorldSubsystem.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::SubtitleWorldSubsystem)

// World 자막 목록이다(Docs/Design/AudioSystem 3.59.3절). 목록 규칙은 UE
// USubtitlesSubsystem::AddAndDisplaySubtitle과 같고, 묶는 기준은 자막 값이 아니라 재생 handle이다.
namespace rocks {

SubtitleWorldSubsystem::SubtitleWorldSubsystem(Allocator& allocator) noexcept
    : active_{Array<Item>(allocator), Array<Item>(allocator), Array<Item>(allocator)},
      pending_(allocator) {
    static_assert(SubtitleTypeCount == 3);
}

SubtitleWorldSubsystem::~SubtitleWorldSubsystem() = default;

WorldSubsystemType SubtitleWorldSubsystem::Type() noexcept {
    static const SubsystemKey after[] = {SubsystemKeyOf<AudioWorldSubsystem>()};
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<SubtitleWorldSubsystem>();
    type.name = "Subtitles";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<SubtitleWorldSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    type.optionalDependencies = Span<const SubsystemKey>(after, 1);
    return type;
}

Result<void> SubtitleWorldSubsystem::Initialize(World& world) noexcept {
    world_ = &world;
    engine_ = GetEngineSubsystem<AudioEngineSubsystem>(world);
    const AudioWorldSubsystem* audio = world.GetSubsystem<AudioWorldSubsystem>();
    if (engine_ != nullptr && audio != nullptr) {
        scene_ = audio->Scene();
        engine_->SetSubtitleObserver(scene_, this);
    }

    return Result<void>::Success();
}

void SubtitleWorldSubsystem::OnWorldEndPlay(World& world) noexcept {
    (void)world;
    Release();
}

void SubtitleWorldSubsystem::Deinitialize(World& world) noexcept {
    (void)world;
    Release();
    engine_ = nullptr;
    world_ = nullptr;
}

void SubtitleWorldSubsystem::Release() noexcept {
    if (engine_ != nullptr && scene_.IsValid()) {
        engine_->SetSubtitleObserver(scene_, nullptr);
    }

    scene_ = AudioSceneId{};
    HideAll();
}

bool SubtitleWorldSubsystem::Enabled() const noexcept {
    if (engine_ != nullptr) {
        return engine_->SubtitlesEnabled();
    }

    // 오디오가 없는 구성도 CVar를 따른다. 오디오 엔진과 같게 World별 값이 아니라 앱 전체 값을
    // 읽는다. 설정 문맥이 없는 World(CVar 범위 Global)는 늘 켜져 있다.
    return world_ == nullptr || world_->CVarScope().IsGlobal() ||
           engine_audio_detail::SubtitlesEnabledVar.Get() != 0;
}

bool SubtitleWorldSubsystem::IsHeld(const Item& item) const noexcept {
    return engine_ != nullptr && item.view.playback.IsValid() &&
           (engine_->IsPlaybackPaused(item.view.playback) || engine_->IsScenePaused(scene_));
}

const ActiveSubtitle* SubtitleWorldSubsystem::Visible(SubtitleType type) const noexcept {
    return ActiveAt(type, 0);
}

uint32 SubtitleWorldSubsystem::ActiveCount(SubtitleType type) const noexcept {
    const uint32 lane = static_cast<uint32>(type);
    return lane < SubtitleTypeCount ? static_cast<uint32>(active_[lane].Size()) : 0;
}

const ActiveSubtitle* SubtitleWorldSubsystem::ActiveAt(SubtitleType type,
                                                       uint32 index) const noexcept {
    return index < ActiveCount(type) ? &active_[static_cast<uint32>(type)][index].view : nullptr;
}

Result<SubtitleHandle> SubtitleWorldSubsystem::Show(SubtitleValue value,
                                                    Optional<float> duration) noexcept {
    using Shown = Result<SubtitleHandle>;
    // 길이는 인자가 정하므로 값의 길이 검사는 끈다.
    value.durationMode = SubtitleDurationMode::SoundDuration;
    if (auto valid = ValidateSubtitleValue(value); !valid) {
        return Shown::Failure(valid.Error());
    }

    if (value.text.IsEmpty() || static_cast<uint32>(value.type) >= SubtitleTypeCount ||
        (duration.HasValue() &&
         (!math::IsFinite(duration.Value()) || duration.Value() < MinSubtitleDuration))) {
        return Shown::Failure(ErrorCode::InvalidArgument);
    }

    if (!Enabled()) {
        return Shown::Success(SubtitleHandle{});
    }

    const SubtitleHandle handle{nextHandle_++};
    Item item;
    item.view.handle = handle;
    item.view.text = Move(value.text);
    item.view.type = value.type;
    item.view.priority = value.priority;
    item.delay = static_cast<double>(value.startOffset);
    item.delayed = value.startOffset > 0.0f;
    item.timed = duration.HasValue();
    item.remaining = item.timed ? static_cast<double>(duration.Value()) : 0.0;
    auto submitted = Submit(Move(item));
    NoteVisible();
    if (!submitted) {
        return Shown::Failure(submitted.Error());
    }

    return Shown::Success(submitted.Value() ? handle : SubtitleHandle{});
}

void SubtitleWorldSubsystem::Hide(SubtitleHandle handle) noexcept {
    if (!handle.IsValid()) {
        return;
    }

    const auto remove = [handle](Array<Item>& items) noexcept {
        for (usize index = 0; index < items.Size(); ++index) {
            if (items[index].view.handle == handle) {
                (void)items.TryRemoveAt(index);
                return;
            }
        }
    };
    for (Array<Item>& lane : active_) {
        remove(lane);
    }

    remove(pending_);
    NoteVisible();
}

void SubtitleWorldSubsystem::HideAll() noexcept {
    for (Array<Item>& lane : active_) {
        lane.Clear();
    }

    pending_.Clear();
    NoteVisible();
}

void SubtitleWorldSubsystem::OnSubtitlesStarted(const SubtitlePlayback& playback) noexcept {
    if (!Enabled() || !playback.subtitles) {
        return;
    }

    for (const SubtitleValue& value : playback.subtitles->entries) {
        const double offset = static_cast<double>(value.startOffset);
        Item item;
        item.view.playback = playback.handle;
        item.view.type = value.type;
        item.view.priority =
            playback.priority.HasValue() ? playback.priority.Value() : value.priority;
        item.delay = offset - playback.startSeconds;
        item.delayed = value.startOffset > 0.0f;
        item.timed = value.durationMode == SubtitleDurationMode::FixedDuration;
        item.remaining = static_cast<double>(value.duration);
        if (item.delay < 0.0) {
            // 시작 위치가 자막 구간 안이다: 이미 흐른 만큼 짧게 남는다.
            item.remaining += item.delay;
            item.delay = 0.0;
        }

        if (item.timed && item.remaining <= 0.0) {
            continue;
        }

        item.view.handle = SubtitleHandle{nextHandle_++};
        item.view.text = value.text.Clone();
        if (auto submitted = Submit(Move(item)); !submitted) {
            Log::Warning(LogEngineAudio, "A subtitle could not be shown ({Error})",
                         ErrorCodeName(submitted.Error()));
        }
    }

    NoteVisible();
}

void SubtitleWorldSubsystem::OnSubtitlesEnded(PlaybackHandle handle) noexcept {
    // 길이가 정해진 항목은 소리가 먼저 끝나도 남는다(UE와 같다).
    const auto remove = [handle](Array<Item>& items) noexcept {
        for (usize index = items.Size(); index > 0; --index) {
            const Item& item = items[index - 1];
            if (!item.timed && item.view.playback == handle) {
                (void)items.TryRemoveAt(index - 1);
            }
        }
    };
    for (Array<Item>& lane : active_) {
        remove(lane);
    }

    remove(pending_);
    NoteVisible();
}

Result<bool> SubtitleWorldSubsystem::Submit(Item item) noexcept {
    if (item.delay <= 0.0) {
        return Activate(Move(item));
    }

    if (auto added = pending_.TryPushBack(Move(item)); !added) {
        return Result<bool>::Failure(added.Error());
    }

    return Result<bool>::Success(true);
}

Result<bool> SubtitleWorldSubsystem::Activate(Item item) noexcept {
    Array<Item>& lane = active_[static_cast<uint32>(item.view.type)];
    // 한 종류에 떠 있는 항목의 우선순위는 늘 같다(낮은 것은 지우고 높은 것이 있으면 받지 않는다).
    if (!lane.IsEmpty() && lane[0].view.priority > item.view.priority) {
        return Result<bool>::Success(false);
    }

    if (!lane.IsEmpty() && lane[0].view.priority < item.view.priority) {
        lane.Clear();
    }

    const usize at = item.delayed ? 0 : lane.Size();
    if (auto added = lane.TryInsert(Move(item), at); !added) {
        return Result<bool>::Failure(added.Error());
    }

    return Result<bool>::Success(true);
}

void SubtitleWorldSubsystem::Advance(double seconds) noexcept {
    for (Array<Item>& lane : active_) {
        for (usize index = lane.Size(); index > 0; --index) {
            Item& item = lane[index - 1];
            if (!item.timed || IsHeld(item)) {
                continue;
            }

            item.remaining -= seconds;
            if (item.remaining <= 0.0) {
                (void)lane.TryRemoveAt(index - 1);
            }
        }
    }

    for (Item& item : pending_) {
        if (!IsHeld(item)) {
            item.delay -= seconds;
        }
    }

    // 한 프레임에 여럿이 뜨면 먼저 뜰 것부터 넣는다(같으면 먼저 온 것).
    while (true) {
        usize next = pending_.Size();
        for (usize index = 0; index < pending_.Size(); ++index) {
            if (pending_[index].delay <= 0.0 &&
                (next == pending_.Size() || pending_[index].delay < pending_[next].delay)) {
                next = index;
            }
        }

        if (next == pending_.Size()) {
            return;
        }

        Item item = Move(pending_[next]);
        (void)pending_.TryRemoveAt(next);
        // 프레임 안에서 이미 지난 만큼 길이에서 뺀다.
        item.remaining += item.delay;
        item.delay = 0.0;
        if (item.timed && item.remaining <= 0.0) {
            continue;
        }

        if (auto activated = Activate(Move(item)); !activated) {
            Log::Warning(LogEngineAudio, "A delayed subtitle could not be shown ({Error})",
                         ErrorCodeName(activated.Error()));
        }
    }
}

void SubtitleWorldSubsystem::OnTick(World& world, const TickContext& context) noexcept {
    (void)world;
    if (!Enabled()) {
        HideAll();
        return;
    }

    if (!context.paused) {
        Advance(context.deltaSeconds);
        NoteVisible();
    }
}

void SubtitleWorldSubsystem::NoteVisible() noexcept {
    bool changed = false;
    for (uint32 lane = 0; lane < SubtitleTypeCount; ++lane) {
        const SubtitleHandle front =
            active_[lane].IsEmpty() ? SubtitleHandle{} : active_[lane][0].view.handle;
        changed = changed || !(front == shown_[lane]);
        shown_[lane] = front;
    }

    revision_ += changed ? 1 : 0;
}

} // namespace rocks
