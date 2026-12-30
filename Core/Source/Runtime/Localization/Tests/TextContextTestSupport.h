#pragma once

#include <Localization/CultureTag.h>
#include <Localization/TextContext.h>
#include <Platform/Fatal.h>

namespace rocks::test::localization {

// catalog 하나로 된 사슬의 해석 문맥이다(시험용). 만들 수 없으면 Fatal이다 — 실패를 보는 시험은
// TextContextSnapshot::Create를 직접 부른다.
inline TextContextSnapshot ContextOf(const CatalogSnapshot& catalog) noexcept {
    auto made = TextContextSnapshot::Create(CultureTag::Parse(catalog.Culture()).Value(),
                                            Span<const CatalogSnapshot>(&catalog, 1));
    if (!made) {
        platform::Fatal("The test text context could not be created");
    }

    return Move(made.Value());
}

} // namespace rocks::test::localization
