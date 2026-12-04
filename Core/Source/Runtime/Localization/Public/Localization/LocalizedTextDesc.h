#pragma once

#include <Localization/Text.h>

namespace rocks {

// 코드에 선언하는 지역화 문구 하나다(UE NSLOCTEXT(Namespace, Key, Source) — Docs/Design/RocksStrata
// 16.13절). 번역 자리(TextId)는 (textNamespace, key)에서 만들고, 원문이 바뀌었는지는 원문 파생 값
// (sourceRevision)으로 안다. 원문은 영어다. 모든 칸은 상수 문자열을 가리킨다(표는 inline
// constexpr). key는 대소문자를 가린다(UE FTextKey와 같다).
//
// 사용 예(모듈마다 자기 namespace):
//   inline constexpr LocalizedTextDesc FileMenuText{"Strata.Shell", "Menu.File", "File"};
//   auto text = MakeLocalizedText(allocator, FileMenuText);
struct LocalizedTextDesc {
    // 모듈·영역 이름이다(예 "Strata.Shell").
    StringView textNamespace{};
    // namespace 안에서 유일한 영어 식별자다(예 "Menu.File").
    StringView key{};
    // 영어 원문이다(번역이 없으면 이것이 보인다).
    StringView source{};
};

// TextId·revision 파생 도메인이다. 입력 형식이나 해시를 바꾸면 새 판 이름을 쓴다(지금 값을 가진
// 번역이 조용히 다른 자리로 옮겨 가거나 낡음으로 바뀌지 않게 — WE-D18과 같은 규칙).
inline constexpr StringView CodeTextKeyDomain = "Rocks.Text.CodeKey.v1";
inline constexpr StringView CodeTextSourceDomain = "Rocks.Text.CodeSource.v1";

// (textNamespace, key)의 TextId다: DeriveGuid(CodeTextKeyDomain, [textNamespace, key]). 원문은 넣지
// 않는다(원문을 고쳐도 번역 자리가 같다). 빈 값도 계산한다(검사는 MakeLocalizedText).
ROCKS_LOCALIZATION_API TextId CodeTextId(StringView textNamespace, StringView key) noexcept;

// 원문의 revision이다: DeriveGuid(CodeTextSourceDomain, [source])의 high, 0이면 1(Text::Localized는
// 0을 받지 않는다). 원문이 바뀌면 값이 바뀌어 번역이 낡음으로 진단된다.
ROCKS_LOCALIZATION_API uint64 CodeTextSourceRevision(StringView source) noexcept;

// desc로 Localized Text를 만든다. 오류: 빈 textNamespace·key InvalidArgument, 원문 검사(유효
// UTF-8)·할당 오류는 Text::Localized의 것.
ROCKS_LOCALIZATION_API Result<Text> MakeLocalizedText(Allocator& allocator,
                                                      const LocalizedTextDesc& desc) noexcept;

// desc를 catalog로 푼 문자열이다(UI 부품에 넘길 표시 문자열). catalog가 유효한데 번역이 없거나
// 낡아 원문으로 보이면 namespace·key·culture와 함께 Warning을 남긴다(빈 catalog — 번역을 싣지 않은
// 상태 — 는 원문이 정상이라 남기지 않는다). 오류는 MakeLocalizedText·ResolveText·할당 오류다.
//
// 사용 예:
//   auto shown = ResolveLocalizedText(allocator, FileMenuText, catalog);
//   if (shown) { menu.AddEntry(shown.Value().View(), action); }
ROCKS_LOCALIZATION_API Result<String> ResolveLocalizedText(Allocator& allocator,
                                                           const LocalizedTextDesc& desc,
                                                           const CatalogSnapshot& catalog) noexcept;

// 표 안에 같은 (textNamespace, key)가 둘이면 AlreadyExists, 빈 textNamespace·key는
// InvalidArgument다. 표를 쓰는 모듈이 시작 때 부른다(O(n^2) — 표는 수백 항목 이하다).
ROCKS_LOCALIZATION_API Result<void>
CheckLocalizedTextTable(Span<const LocalizedTextDesc> table) noexcept;

// 빌드 때 검사다: 표의 (textNamespace, key)가 모두 비어 있지 않고 서로 다르면 참이다.
//
// 사용 예:
//   static_assert(IsValidLocalizedTextTable(ShellTextTable), "Shell text keys must be unique");
template <usize Count>
constexpr bool IsValidLocalizedTextTable(const LocalizedTextDesc (&table)[Count]) noexcept {
    for (usize index = 0; index < Count; ++index) {
        if (table[index].textNamespace.IsEmpty() || table[index].key.IsEmpty()) {
            return false;
        }

        for (usize other = 0; other < index; ++other) {
            if (table[other].textNamespace == table[index].textNamespace &&
                table[other].key == table[index].key) {
                return false;
            }
        }
    }

    return true;
}

} // namespace rocks
