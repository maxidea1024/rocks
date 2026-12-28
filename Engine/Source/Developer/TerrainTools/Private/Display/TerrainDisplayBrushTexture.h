#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks {

class TerrainBrushImage;
class TerrainRenderTexture;

} // namespace rocks

namespace rocks::terrain {

// 화면에 보일 붓 그림의 한 변 상한이다. 큰 그림은 절반씩 줄인다. 적용은 원래 그림으로 한다.
inline constexpr int32 TerrainDisplayBrushTextureSide = 1024;

// 붓 그림을 렌더 텍스처의 값으로 바꾼다(Docs/Design/Terrain 8.9.4절): 색의 세 채널이 모두 그림의
// 값이고 mip은 짧은 변이 1이 될 때까지 있다. 렌더 텍스처는 Acquire가 만든다. 오류: 할당 실패.
Result<SharedPtr<TerrainRenderTexture>>
MakeTerrainBrushTexture(const TerrainBrushImage& image) noexcept;

} // namespace rocks::terrain

#endif // ROCKS_WITH_EDITOR_DATA
