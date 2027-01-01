#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <PlantGraph/Surface/PlantBarkTexture.h>

namespace rocks::plant {

// 나무껍질 시트의 세로 띠 하나다(Docs/Design/Foliage 20.5절 — UE FPVTextureGenerationParams).
// 같은 번호의 머티리얼 항목이 쓴다.
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantBarkStrip {
    ROCKS_GENERATED_BODY()

    explicit PlantBarkStrip(Allocator& allocator) noexcept : textures(allocator) {
    }

    // other의 값을 모두 복사한다. 오류: 할당 실패.
    Result<void> TryCopyFrom(const PlantBarkStrip& other) noexcept;

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantBarkStrip& strip) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Bark", Min = 0.001, Max = 100, SliderMin = 0.1, SliderMax = 4,
                   Help = "Makes the strip wider or narrower in the sheet. 1 keeps the shape of "
                          "the texture. The bark looks the same, only sharper or softer.")
    float width = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Bark", Min = 0, Max = 0.45,
                   Help = "Share of the strip kept on each side as a margin, so that strips do not "
                          "bleed into each other far away.")
    float padding = 0.1f;
    ROCKS_PROPERTY(Edit, Category = "Bark", Min = 1, Max = 64, SliderMax = 8,
                   Help = "Repeats of the texture around a branch.")
    int32 tilesAround = 1;
    ROCKS_PROPERTY(Edit, Category = "Bark", Min = 1, Max = 64, SliderMax = 8,
                   Help = "Repeats of the texture from the bottom to the top of the sheet.")
    int32 tilesAlong = 1;
    ROCKS_PROPERTY(Edit, Category = "Bark",
                   Help = "Textures of the bark. The first one sets the shape of the strip.")
    Array<PlantBarkTexture> textures;
};

} // namespace rocks::plant
