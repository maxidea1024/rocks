#pragma once

#include <AssetDatabase/AssetImporter.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

namespace rocks::exchange_detail {

// 머티리얼 임포트 결과 태그와 값이다(Docs/Design/UnrealExchange 8.9절 5번 — 결과 1·2·3번).
inline constexpr StringView MaterialResultTag = "UnrealExchange.MaterialResult";
inline constexpr StringView MaterialResultTranslated = "Translated";
inline constexpr StringView MaterialResultBaked = "Baked";
inline constexpr StringView MaterialResultDefault = "Default";
// 결과 번호 순서의 태그 값이다(번호는 1부터).
inline constexpr StringView MaterialResultValues[] = {MaterialResultTranslated, MaterialResultBaked,
                                                      MaterialResultDefault};
inline constexpr uint64 UnknownMaterialResult = 0;
inline constexpr uint32 MaterialResultChangedShift = 32;

// 태그 값의 결과 번호다(모르는 값은 UnknownMaterialResult).
inline uint64 MaterialResultNumber(StringView value) noexcept {
    uint64 number = 1;
    for (const StringView& known : MaterialResultValues) {
        if (known == value) {
            return number;
        }

        ++number;
    }

    return UnknownMaterialResult;
}

// MaterialResultChanged의 detail이다(8.9절 10번 UX6b3 1 — 옛 번호 << 32 | 새 번호).
inline uint64 MaterialResultChangedDetail(StringView before, StringView after) noexcept {
    return MaterialResultNumber(before) << MaterialResultChangedShift | MaterialResultNumber(after);
}

// 옛 소유 기록 태그에서 이번 결과와 다른 결과 태그를 찾는다(8.9절 10번 UX6b3 1). 새 임포트·옛 태그
// 없음·같은 결과면 nullptr이다. 돌려준 포인터는 previous가 사는 동안 유효하다.
inline const ImportTag* FindChangedMaterialResult(Span<const ImportTag> previous,
                                                  StringView result) noexcept {
    for (const ImportTag& tag : previous) {
        if (tag.key.View() == MaterialResultTag && tag.value.View() != result) {
            return &tag;
        }
    }

    return nullptr;
}

} // namespace rocks::exchange_detail
