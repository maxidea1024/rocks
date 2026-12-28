#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <TerrainTools/Brush/TerrainBrushImage.h>
#include <TerrainTools/Brush/TerrainImageChannel.h>
#include <TextureTools/TextureSourceConvert.h>

namespace rocks {

struct TextureSource;

// 텍스처 원본의 mip 0을 선형으로 풀고 channel 하나를 붓 그림으로 옮긴다(Docs/Design/Terrain 8.9.4절
// — UE ULandscapeEditorObject::LoadAlphaTextureSourceData). bulk는 원본 bulk byte 전체다. 값은 0과
// 1 사이로 자르고, 형식에 없는 channel은 Red를 쓴다. 몇 줄씩 풀어 큰 텍스처도 메모리를 적게 쓴다.
//
// 사용 예:
//   auto image = DecodeTerrainBrushImage(texture.source, TextureSourceGammaOf(texture), bulk,
//                                        TerrainImageChannel::Alpha);
//
// 오류: 원본이 없으면 NotFound, 한 변이 TerrainBrushImage::MaxSide를 넘으면 CapacityExceeded,
// bulk가 짧으면 CorruptData, DecodeTextureSourceLinear의 오류, 할당 실패 OutOfMemory.
Result<SharedPtr<const TerrainBrushImage>>
DecodeTerrainBrushImage(const TextureSource& source, TextureSourceGamma gamma,
                        Span<const uint8> bulk, TerrainImageChannel channel) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
