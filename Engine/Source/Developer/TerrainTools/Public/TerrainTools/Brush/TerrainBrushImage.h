#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks {

// Alpha와 Pattern 붓의 그림이다(Docs/Design/Terrain 8.9.4절 — UE AlphaTextureData). 텍스처의
// channel 하나를 0–255로 옮긴 것이고 만든 뒤에는 바뀌지 않는다. 적용과 화면 표시가 같은 객체를
// 나누어 쓴다.
//
// 사용 예:
//   auto image = TerrainBrushImage::Create(IntVec2(2, 1), Move(values));   // values = {0, 255}
//   image.Value()->Sample(Vec2d(0.5, 0.0)) == 0.5f
class ROCKS_TERRAINTOOLS_API TerrainBrushImage final {
public:
    // 한 변의 상한이다.
    static constexpr int32 MaxSide = 8192;

    // values는 행 우선(y 바깥)이다. 오류: 한 변이 1–MaxSide 밖이거나 수가 다르면 InvalidArgument,
    // 할당 실패 OutOfMemory(둘 다 values는 그대로다).
    static Result<SharedPtr<const TerrainBrushImage>> Create(IntVec2 size,
                                                             Array<uint8>&& values) noexcept;

    // 직접 부르지 않는다(Create가 검사한 값으로 부른다).
    TerrainBrushImage(IntVec2 size, Array<uint8>&& values) noexcept;

    TerrainBrushImage(const TerrainBrushImage&) = delete;
    TerrainBrushImage& operator=(const TerrainBrushImage&) = delete;

    IntVec2 Size() const noexcept {
        return size_;
    }

    Span<const uint8> Values() const noexcept {
        return values_.View();
    }

    // texel 자리의 값(0–1)이다. 정수 자리가 texel 하나의 값이고 사이는 네 texel을 섞는다. 그림은
    // 네 방향으로 되풀이된다. texel은 유한해야 한다(계약).
    float Sample(const Vec2d& texel) const noexcept;

private:
    IntVec2 size_{};
    Array<uint8> values_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
