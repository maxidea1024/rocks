#pragma once

#include <Font/PrebakedFontMetrics.h>
#include <Object/AssetBoundsData.h>

namespace rocks {

// 글꼴 에셋을 읽기 전에 월드 글자의 크기를 셈할 값이다(Docs/Design/Font 18.5절). 그릴 수 없는
// 글꼴이면 metrics가 비어 있다(Height 0).
//
// 사용 예:
//   const auto* data = static_cast<const FontBoundsData*>(
//       source.FindData(font.asset, GeneratedType<Font>::Id()));
//   if (data != nullptr) { ... LayPrebakedText(data->metrics, text, options, layout) ... }
struct FontBoundsData final : AssetBoundsData {
    explicit FontBoundsData(Allocator& allocator) noexcept : metrics(allocator) {
    }

    PrebakedFontMetrics metrics;
};

} // namespace rocks
