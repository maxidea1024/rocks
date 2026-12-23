#pragma once

#include <AudioAssets/SubtitleTypes.h>
#include <Base/Compiler.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <Meta/Annotations.h>

namespace rocks {

// 사운드에 붙이는 자막 하나다(Docs/Design/AudioSystem 3.59.2절, UE FSubtitleAssetData). 사운드를
// 재생하면 startOffset 뒤에 뜨고 durationMode대로 사라진다. 글자는 번역되는 Text다.
//
// 사용 예(문이 열리는 소리의 자막 방송):
//   SubtitleEntry entry(allocator);
//   entry.type = SubtitleType::ClosedCaption;
//   entry.text = Move(doorCreaks);
//   entry.durationMode = SubtitleDurationMode::FixedDuration;
//   entry.duration = 2.0f;
//   (void)clip.subtitles.TryPushBack(Move(entry));
ROCKS_STRUCT()
struct SubtitleEntry {
    ROCKS_GENERATED_BODY()

    explicit SubtitleEntry(Allocator& allocator) noexcept
#if ROCKS_WITH_EDITOR_DATA
        : comment(allocator)
#endif
    {
        (void)allocator;
    }

    // 보일 글자다. 비었으면 이 항목은 뜨지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Subtitle") Text text;
    ROCKS_PROPERTY(Edit, Category = "Subtitle", DisplayName = "Duration Mode",
                   Help = "When the subtitle disappears.")
    SubtitleDurationMode durationMode = SubtitleDurationMode::SoundDuration;
    // 보이는 시간(초, ≥ MinSubtitleDuration)이다. FixedDuration일 때만 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Subtitle", Min = 0.05, Units = "Seconds",
                   EnableIf = "durationMode == SubtitleDurationMode::FixedDuration")
    float duration = DefaultSubtitleDuration;
    // 소리가 시작한 뒤 뜨기까지의 시간(초, ≥ 0)이다.
    ROCKS_PROPERTY(Edit, Category = "Subtitle", DisplayName = "Start Offset", Min = 0,
                   Units = "Seconds")
    float startOffset = 0.0f;
    // 같은 종류의 자막이 겹치면 큰 값만 보인다.
    ROCKS_PROPERTY(Edit, Category = "Subtitle") float priority = DefaultSubtitlePriority;
    ROCKS_PROPERTY(Edit, Category = "Subtitle", DisplayName = "Subtitle Type")
    SubtitleType type = SubtitleType::Subtitle;

#if ROCKS_WITH_EDITOR_DATA
    // 만든 이의 메모다(실행 중에는 없다).
    ROCKS_PROPERTY(Edit, EditorOnly, Category = "Subtitle") String comment;
#endif
};

} // namespace rocks
