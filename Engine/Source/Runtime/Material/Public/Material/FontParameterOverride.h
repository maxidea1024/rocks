#pragma once

#include <Font/Font.h>
#include <MaterialSchema/ParameterKey.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>

// 글꼴 파라미터 override다(Docs/Design/MaterialSystem 6.15절 3항, UE FFontParameterValue —
// FontValue·FontPage). 값은 글꼴과 페이지 번호이고, 실행은 그 페이지의 텍스처를
// 쓴다(ResolveFontPage). 글꼴이 비면 override가 아니다(부모 값).
namespace rocks {

ROCKS_STRUCT()
struct FontParameterOverride {
    ROCKS_GENERATED_BODY()

    explicit FontParameterOverride(Allocator& allocator) noexcept : key(allocator) {
    }

    ROCKS_PROPERTY() material::ParameterKey key;
    ROCKS_PROPERTY() ObjectRef<Font> font;
    // 글꼴 텍스처 페이지 번호다.
    ROCKS_PROPERTY() int32 page = 0;
};

} // namespace rocks
