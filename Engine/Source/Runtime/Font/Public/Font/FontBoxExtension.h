#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 글자 칸을 네 쪽으로 넓히는 화소 수다(UE ExtendBoxTop 등 — Docs/Design/Font 5.2절). 칸 밖으로
// 나가는 획이 잘릴 때 쓴다.
ROCKS_STRUCT()
struct FontBoxExtension {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Extend Box", Min = 0, Max = 1024) int32 top = 0;
    ROCKS_PROPERTY(Edit, Category = "Extend Box", Min = 0, Max = 1024) int32 bottom = 0;
    ROCKS_PROPERTY(Edit, Category = "Extend Box", Min = 0, Max = 1024) int32 left = 0;
    ROCKS_PROPERTY(Edit, Category = "Extend Box", Min = 0, Max = 1024) int32 right = 0;

    friend bool operator==(const FontBoxExtension&, const FontBoxExtension&) noexcept = default;
};

} // namespace rocks
