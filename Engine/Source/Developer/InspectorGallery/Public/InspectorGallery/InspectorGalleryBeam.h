#pragma once

#include <Core/Math/Color.h>
#include <Meta/Annotations.h>

namespace rocks::inspector_gallery {

// 갤러리 InstancedStruct에 담는 둘째 struct다(Docs/Design/RocksStrata 29장 ST6e2 — 형 콤보 후보).
ROCKS_STRUCT()
struct InspectorGalleryBeam {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Beam") float width = 4.0f;
    ROCKS_PROPERTY(Edit, Category = "Beam") LinearColor color { 0.2f, 0.6f, 1.0f, 1.0f };
};

} // namespace rocks::inspector_gallery
