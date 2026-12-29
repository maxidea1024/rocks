#pragma once

#include <AssetDatabase/ImportRecord.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

namespace rocks::exchange_detail {

// 임포트 결과를 적은 태그를 재임포트에서 견주는 도우미다(Docs/Design/UnrealExchange 8.9절 10번,
// 27.5절). 결과의 번호는 값 목록의 차례이고 1부터다.
inline constexpr uint64 UnknownResult = 0;
inline constexpr uint32 ResultChangedShift = 32;

inline uint64 ResultNumber(Span<const StringView> values, StringView value) noexcept {
    for (usize index = 0; index < values.Size(); ++index) {
        if (values[index] == value) {
            return index + 1;
        }
    }

    return UnknownResult;
}

// 결과가 바뀌었다는 경고의 detail이다. 옛 번호 << 32 | 새 번호다.
inline uint64 ResultChangedDetail(Span<const StringView> values, StringView before,
                                  StringView after) noexcept {
    return ResultNumber(values, before) << ResultChangedShift | ResultNumber(values, after);
}

// 옛 소유 기록의 태그에서 key의 값이 value와 다른 것을 찾는다. 새 임포트이거나 옛 태그가 없거나
// 같으면 nullptr이다. 돌려준 포인터는 previous가 사는 동안 유효하다.
inline const ImportTag* FindChangedTag(Span<const ImportTag> previous, StringView key,
                                       StringView value) noexcept {
    for (const ImportTag& tag : previous) {
        if (tag.key.View() == key && tag.value.View() != value) {
            return &tag;
        }
    }

    return nullptr;
}

} // namespace rocks::exchange_detail
