#pragma once

#include <Core/Memory/Allocator.h>
#include <Font/TypefaceDesc.h>
#include <Meta/Annotations.h>

namespace rocks {

// 다른 typeface에 글자가 없을 때 쓰는 typeface다(UE FCompositeFallbackFont — Docs/Design/Font
// 4.3.1절). 비어 있어도 된다.
ROCKS_STRUCT()
struct FallbackFontDesc {
    ROCKS_GENERATED_BODY()

    explicit FallbackFontDesc(Allocator& allocator) noexcept : typeface(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Fallback") TypefaceDesc typeface;
    // 기본 글꼴과 크기를 맞추는 배율이다.
    ROCKS_PROPERTY(Edit, Category = "Fallback", Min = 0, ExclusiveMin) float scalingFactor = 1.0f;
};

} // namespace rocks
