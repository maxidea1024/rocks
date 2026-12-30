#pragma once

#include <Core/Memory/Allocator.h>
#include <Font/TypefaceEntryDesc.h>
#include <Meta/Annotations.h>
#include <Object/StructRefArray.h>

namespace rocks {

// 한 벌의 face다(UE FTypeface — Docs/Design/Font 4.3.1절). 보통 굵기와 기울임마다 하나씩 둔다.
// 이름이 맞는 것이 없으면 첫 entry를 쓴다.
ROCKS_STRUCT()
struct TypefaceDesc {
    ROCKS_GENERATED_BODY()

    explicit TypefaceDesc(Allocator& allocator) noexcept : entries(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Typeface", ElementTitle = "name")
    StructRefArray<TypefaceEntryDesc> entries;
};

} // namespace rocks
