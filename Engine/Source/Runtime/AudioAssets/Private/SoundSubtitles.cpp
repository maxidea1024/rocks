#include "AudioAssetsValidation.h"

#include <AudioAssets/SoundSubtitles.h>
#include <AudioAssets/SubtitleEntry.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

// 자막 스냅숏 만들기와 검사다(Docs/Design/AudioSystem 3.59.2절).
namespace rocks {

namespace {

// 넘겨받은 목록을 공유 사본으로 둔다.
Result<SoundSubtitlesRef> Share(Array<SubtitleValue>&& values, Allocator& allocator) noexcept {
    using Made = Result<SoundSubtitlesRef>;
    auto made = SharedPtr<SoundSubtitles>::TryMake(allocator, allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    made.Value()->entries = Move(values);
    return Made::Success(SoundSubtitlesRef(Move(made.Value())));
}

} // namespace

SubtitleValue SubtitleValue::Clone() const noexcept {
    SubtitleValue copy;
    copy.text = text.Clone();
    copy.type = type;
    copy.durationMode = durationMode;
    copy.duration = duration;
    copy.startOffset = startOffset;
    copy.priority = priority;
    return copy;
}

Result<void> ValidateSubtitleValue(const SubtitleValue& value) noexcept {
    const bool fixedDuration = value.durationMode == SubtitleDurationMode::FixedDuration;
    if (static_cast<uint32>(value.type) >= SubtitleTypeCount ||
        static_cast<uint8>(value.durationMode) >
            static_cast<uint8>(SubtitleDurationMode::FixedDuration) ||
        (fixedDuration &&
         (!math::IsFinite(value.duration) || value.duration < MinSubtitleDuration)) ||
        !audio_assets_detail::IsNonNegativeFinite(value.startOffset) ||
        !math::IsFinite(value.priority)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

Result<SoundSubtitlesRef> MakeSoundSubtitles(Span<const SubtitleEntry> entries,
                                             Allocator& allocator) noexcept {
    using Made = Result<SoundSubtitlesRef>;
    if (entries.Size() > MaxSoundSubtitles) {
        return Made::Failure(ErrorCode::CapacityExceeded);
    }

    Array<SubtitleValue> values(allocator);
    for (const SubtitleEntry& entry : entries) {
        if (entry.text.IsEmpty()) {
            continue;
        }

        SubtitleValue value;
        value.text = entry.text.Clone();
        value.type = entry.type;
        value.durationMode = entry.durationMode;
        value.duration = entry.duration;
        value.startOffset = entry.startOffset;
        value.priority = entry.priority;
        if (auto valid = ValidateSubtitleValue(value); !valid) {
            return Made::Failure(valid.Error());
        }

        if (auto pushed = values.TryPushBack(Move(value)); !pushed) {
            return Made::Failure(pushed.Error());
        }
    }

    return values.IsEmpty() ? Made::Success(SoundSubtitlesRef{}) : Share(Move(values), allocator);
}

Result<SoundSubtitlesRef> MakeSoundSubtitle(SubtitleValue value, Allocator& allocator) noexcept {
    using Made = Result<SoundSubtitlesRef>;
    if (value.text.IsEmpty()) {
        return Made::Success(SoundSubtitlesRef{});
    }

    if (auto valid = ValidateSubtitleValue(value); !valid) {
        return Made::Failure(valid.Error());
    }

    Array<SubtitleValue> values(allocator);
    if (auto pushed = values.TryPushBack(Move(value)); !pushed) {
        return Made::Failure(pushed.Error());
    }

    return Share(Move(values), allocator);
}

} // namespace rocks
