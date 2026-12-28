#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// 텍스처 패치가 읽는 텍스처의 channel 하나다(Docs/Design/Terrain 15.5절). 값은 모두 유한하고,
// PackedHeight면 0–65535의 heightmap 값이다. 만든 뒤에는 바꾸지 않으므로 어느 스레드에서나 읽는다.
//
// 사용 예:
//   TerrainPatchImage image;
//   image.size = IntVec2(2, 1);
//   (void)image.values.TryPushBack(0.0f);
//   (void)image.values.TryPushBack(1.0f);
//   const double middle = image.Sample(Vec2d(0.5, 0.5));   // 0.5
struct ROCKS_TERRAIN_API TerrainPatchImage {
    IntVec2 size;
    // 위 줄부터 size.x × size.y개다.
    Array<float> values{TerrainAllocator()};

    // uv 자리의 값이다. 이웃 texel 넷을 섞고, 0–1 밖은 되풀이한다(GPU의 bilinear, wrap 샘플러와
    // 같다). texel (x, y)의 가운데는 ((x + 0.5) / size.x, (y + 0.5) / size.y)다. 비었거나 uv가
    // 유한하지 않으면 0이다.
    double Sample(const Vec2d& uv) const noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
