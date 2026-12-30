#pragma once

#include <Collision/BodyMaterial.h>
#include <Core/Result.h>

namespace rocks {
class ByteReader;
class ByteWriter;
} // namespace rocks

// 물리 재질 값 하나의 byte다. 편집 충돌 데이터(TerrainCollisionDataFormat)와 쿠킹한 충돌 데이터
// (TerrainCookedCollisionData)가 함께 쓴다. 자리를 바꾸면 두 형식의 판을 모두 올린다.
namespace rocks::terrain {

void WriteBodyMaterial(ByteWriter& writer, const BodyMaterial& material) noexcept;

// 오류: 잘림과 모르는 combine 값 CorruptData. 나머지 값의 범위는 TerrainCollisionData::Validate가
// 본다.
Result<BodyMaterial> ReadBodyMaterial(ByteReader& reader) noexcept;

} // namespace rocks::terrain
