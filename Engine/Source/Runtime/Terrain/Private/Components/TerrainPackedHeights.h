#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

namespace rocks {
class ByteReader;
class ByteWriter;
} // namespace rocks

// 정사각 높이 배열을 무손실로 줄여 적고 읽는다(Docs/Design/Terrain 9.7.4절 — 쿠킹한 충돌의 높이).
// 예측과 압축은 heightmap(TerrainTextureCodec)과 같다. 같은 높이는 늘 같은 byte다.
namespace rocks::terrain {

// side × side 높이(행 우선)를 writer에 쓴다. 오류: 길이가 side²이 아님 InvalidArgument, 할당 실패.
Result<void> WritePackedHeights(ByteWriter& writer, Span<const uint16> heights,
                                usize side) noexcept;

// side × side 높이를 읽어 heights를 바꾼다. side는 부르는 쪽이 상한을 확인한 값이다. 오류: 잘림,
// 모르는 저장 방식, 압축 byte 손상, 크기가 다름 CorruptData, 할당 실패.
Result<void> ReadPackedHeights(ByteReader& reader, usize side, Array<uint16>& heights) noexcept;

} // namespace rocks::terrain
