#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 화면 자르기 종횡비다(UE FPlateCropSettings — 37.11.1절). 0이면 자르지 않는다.
ROCKS_STRUCT()
struct PlateCropSettings {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Crop", DisplayName = "Cropped Aspect Ratio",
                   Help = "Aspect ratio to crop to. 0 means no crop.")
    double aspectRatio = 0.0;

    friend bool operator==(const PlateCropSettings& left, const PlateCropSettings& right) noexcept {
        return left.aspectRatio == right.aspectRatio;
    }
};

} // namespace rocks
