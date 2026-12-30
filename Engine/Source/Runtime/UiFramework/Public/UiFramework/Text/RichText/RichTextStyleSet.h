#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <UiFramework/Text/RichText/RichTextRunStyle.h>

namespace rocks::ui {

// 이름 → 리치 텍스트 run 스타일이다(Docs/Design/UiToolkit 27.3절 — UE 리치 텍스트 스타일 표).
// 이름 비교는 대소문자를 구별한다.
//
// 사용 예:
//   RichTextStyleSet styles(allocator);
//   (void)styles.AddDefaults();
//   (void)styles.Set("Rare", {.color = ColorRef::FromTheme(ThemeSlot::AccentPurple)});
class ROCKS_UIFRAMEWORK_API RichTextStyleSet {
public:
    explicit RichTextStyleSet(Allocator& allocator) noexcept;

    // name의 스타일을 두거나 바꾼다. 빈 이름은 InvalidArgument, 할당 실패는 그 오류다.
    Result<void> Set(StringView name, const RichTextRunStyle& style) noexcept;
    // 없으면 nullptr이다.
    const RichTextRunStyle* Find(StringView name) const noexcept;
    // 기본 집합을 더한다(같은 이름은 바꾼다): Bold, Italic, Mono, Code(Mono + Input 바탕 +
    // Foreground 글자), Warning, Error, Muted(White25), Hyperlink(Primary).
    Result<void> AddDefaults() noexcept;
    // other의 모든 스타일을 더한다(같은 이름은 바꾼다 — 전체 글자 툴팁 사본, 27.9절). 할당 실패는
    // 그 오류이고 그때까지 더한 것은 남는다.
    Result<void> AddAll(const RichTextStyleSet& other) noexcept;
    usize Count() const noexcept;
    void Clear() noexcept;

private:
    struct Entry {
        explicit Entry(Allocator& allocator) noexcept : name(allocator) {
        }

        String name;
        RichTextRunStyle style{};
    };

    Allocator& allocator_;
    Array<Entry> entries_;
};

} // namespace rocks::ui
