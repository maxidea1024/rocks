#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 품질 등급마다의 거리장 해상도(em당 화소)다(Docs/Design/Font 4.2절). 등급은 기기 설정이 고른다.
ROCKS_STRUCT()
struct FontDistanceFieldPpem {
    ROCKS_GENERATED_BODY()

    FontDistanceFieldPpem() noexcept = default;

    constexpr FontDistanceFieldPpem(uint32 lowPpem, uint32 mediumPpem, uint32 highPpem) noexcept
        : low(lowPpem), medium(mediumPpem), high(highPpem) {
    }

    ROCKS_PROPERTY(Edit, Category = "Distance Field", DisplayName = "Low Quality", Min = 8,
                   Max = 256)
    uint32 low = 32;
    ROCKS_PROPERTY(Edit, Category = "Distance Field", DisplayName = "Medium Quality", Min = 8,
                   Max = 256)
    uint32 medium = 48;
    ROCKS_PROPERTY(Edit, Category = "Distance Field", DisplayName = "High Quality", Min = 8,
                   Max = 256)
    uint32 high = 64;

    friend bool operator==(const FontDistanceFieldPpem&,
                           const FontDistanceFieldPpem&) noexcept = default;
};

} // namespace rocks
