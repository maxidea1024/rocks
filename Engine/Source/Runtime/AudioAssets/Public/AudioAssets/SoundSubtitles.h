#pragma once

#include <AudioAssets/SubtitleTypes.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>

// 재생 스냅숏이 갖는 자막이다(Docs/Design/AudioSystem 3.59.2절). 에셋 객체가 사라져도 이미 시작한
// 재생의 자막은 그대로다.
namespace rocks {

struct SubtitleEntry;

// 자막 하나의 값이다(SubtitleEntry의 사본 — 글자는 노드를 공유하므로 언어가 바뀌면 표시 쪽이 다시
// 푼다).
struct SubtitleValue {
    Text text;
    SubtitleType type = SubtitleType::Subtitle;
    SubtitleDurationMode durationMode = SubtitleDurationMode::SoundDuration;
    float duration = DefaultSubtitleDuration;
    float startOffset = 0.0f;
    float priority = DefaultSubtitlePriority;

    // 글자 노드를 공유하는 사본이다(할당 없음).
    SubtitleValue Clone() const noexcept;
};

// 사운드 하나의 자막 목록이다(글자가 빈 항목은 없다). 만든 뒤 바뀌지 않는다.
struct SoundSubtitles {
    explicit SoundSubtitles(Allocator& allocator) noexcept : entries(allocator) {
    }

    Array<SubtitleValue> entries;
};

using SoundSubtitlesRef = SharedPtr<const SoundSubtitles>;

// 값 하나를 검사한다: duration은 유한하고 MinSubtitleDuration 이상(FixedDuration일 때만 본다),
// startOffset은 유한하고 0 이상, priority는 유한해야 한다. 아니면 InvalidArgument다.
ROCKS_AUDIOASSETS_API Result<void> ValidateSubtitleValue(const SubtitleValue& value) noexcept;

// 에셋 자막 목록을 스냅숏으로 만든다. 글자가 빈 항목은 빼고, 남은 것이 없으면 null이다.
// allocator는 스레드 안전해야 한다(마지막 참조는 제어 쪽이 놓을 수 있다). 오류: entries가
// MaxSoundSubtitles보다 많으면 CapacityExceeded, 범위 밖 값은 InvalidArgument, 할당 실패.
ROCKS_AUDIOASSETS_API Result<SoundSubtitlesRef>
MakeSoundSubtitles(Span<const SubtitleEntry> entries, Allocator& allocator) noexcept;

// 자막 하나짜리 스냅숏이다(대사 줄이 쓴다). 글자가 비었으면 null이다. 오류는 위와 같다.
ROCKS_AUDIOASSETS_API Result<SoundSubtitlesRef> MakeSoundSubtitle(SubtitleValue value,
                                                                  Allocator& allocator) noexcept;

} // namespace rocks
