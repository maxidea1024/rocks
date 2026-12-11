#pragma once

#include <Meta/Annotations.h>

namespace rocks::inspector_gallery {

// 갤러리 InstancedStruct에 담는 struct 하나다(Docs/Design/RocksStrata 29장 ST6e2 — 형 콤보 후보).
ROCKS_STRUCT()
struct InspectorGalleryPulse {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Pulse") float rate = 2.0f;
    ROCKS_PROPERTY(Edit, Category = "Pulse") int32 repeats = 3;
};

} // namespace rocks::inspector_gallery
