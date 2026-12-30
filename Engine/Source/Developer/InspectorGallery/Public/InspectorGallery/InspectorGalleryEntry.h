#pragma once

#include <Meta/Annotations.h>

namespace rocks::inspector_gallery {

// 갤러리 보조 struct다(Docs/Design/RocksStrata 29장 ST6e2 — 배열 원소·Optional 값).
ROCKS_STRUCT()
struct InspectorGalleryEntry {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Entry") int32 amount = 1;
    ROCKS_PROPERTY(Edit, Category = "Entry") float weight = 0.5f;
};

} // namespace rocks::inspector_gallery
