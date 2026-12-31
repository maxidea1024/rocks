#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Font/FontCodePointRange.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

class TransactionHistory;

// 조합 글꼴에서 typeface가 맡는 몫이다(UE의 Default·Fallback·Sub-Font Family).
enum class FontFamilyKind : uint8 {
    Default,
    Fallback,
    Sub,
};

// 조합 글꼴의 typeface 하나를 가리킨다. 보조 typeface는 목록의 번호가 아니라 객체로 짝을 찾는다:
// 앞의 것을 지우거나 실행 취소해도 같은 것을 가리킨다. 목록의 빈 자리(null)만 번호로 찾는다.
struct FontFamilyRef {
    FontFamilyKind kind = FontFamilyKind::Default;
    // Sub일 때의 FontSubTypeface다. 목록의 빈 자리면 null이다.
    ObjectHandle sub{};
    // Sub일 때 읽은 때의 목록 번호다.
    uint32 subIndex = 0;

    // 같은 typeface인지다.
    bool IsSame(const FontFamilyRef& other) const noexcept {
        return kind == other.kind && sub == other.sub &&
               (kind != FontFamilyKind::Sub || !sub.IsNull() || subIndex == other.subIndex);
    }
};

// entry 하나의 지금 값이다.
struct TypefaceEntryView {
    Name name{};
    ObjectHandle face{};
    int32 subFaceIndex = 0;

    friend bool operator==(const TypefaceEntryView&, const TypefaceEntryView&) noexcept = default;
};

// typeface 하나의 지금 값이다. 배율은 Default에 뜻이 없고, 이름·언어·문자 구간은 Sub에만 있다.
struct FontFamilyView {
    explicit FontFamilyView(Allocator& allocator) noexcept
        : entries(allocator), displayName(allocator), cultures(allocator), ranges(allocator) {
    }

    // 이 이름의 entry 번호다(Name의 비교 — 대소문자 무시). 없으면 entries.Size()다. except 번째는
    // 보지 않는다.
    usize IndexOfName(Name name, usize except = static_cast<usize>(-1)) const noexcept;

    FontFamilyRef ref{};
    Array<TypefaceEntryView> entries;
    float scalingFactor = 1.0f;
    String displayName;
    Array<Name> cultures;
    Array<FontCodePointRange> ranges;
};

// Font 에셋의 조합 글꼴을 한 번에 읽은 사본이다(Docs/Design/Font 17.5절). 조합 글꼴 패널과
// 미리보기는 객체를 빌리지 않고 이것을 견주어 바뀐 칸만 고친다.
//
// 사용 예:
//   CompositeFontView view(allocator);
//   if (auto read = ReadCompositeFont(document.History(), font, view); !read) { return read; }
//   for (const FontFamilyView& family : view.families) { ... }
struct CompositeFontView {
    explicit CompositeFontView(Allocator& allocator) noexcept : families(allocator) {
    }

    // family와 같은 typeface다. 없으면 null이다(지워졌다).
    const FontFamilyView* Find(const FontFamilyRef& family) const noexcept;

    // 기본, 대체, 보조(목록의 차례)다. 읽었으면 늘 둘 이상이다.
    Array<FontFamilyView> families;
    int32 defaultSize = 0;
    // 조합 글꼴 대신 엔진의 기본 글꼴을 쓴다(FontRuntimeSource::DefaultStyle).
    bool usesDefaultStyle = false;
    // face의 ascent·descent 재정의를 줄 높이에 쓴다.
    bool usesLineOverrides = true;
};

// font(Font 에셋)를 읽어 out을 바꾼다. 보조 typeface가 null이거나 읽지 못하는 것이면 entry가 없는
// 채로 자리를 남긴다(패널이 지우는 단추를 보인다). 오류: font의 조회 오류, 할당 실패. 그때 out은
// 뜻이 없다. 소유 스레드 전용이다.
Result<void> ReadCompositeFont(const TransactionHistory& history, ObjectHandle font,
                               CompositeFontView& out) noexcept;

} // namespace rocks::editor
