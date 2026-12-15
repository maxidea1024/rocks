#pragma once

#include <Mesh/SkeletalMesh/Clothing/ClothRenderMapping.h>
#include <Mesh/SkeletalMesh/SkinnedClothSection.h>

// 렌더 매핑 하나의 64 byte 배치다(Docs/Design/ClothSimulation 7.7.3절 — little endian: 위치·법선·
// tangent Vec4 셋, sourceIndices uint16 넷, weight float, 0 채움 4 byte). 쿠킹(CX2)이 쓰고 천
// 렌더러(CX8)가 읽는다.
namespace rocks {

// mapping을 out에 ClothRenderMappingBytes byte로 쓴다(채움 4 byte는 0).
//
// 사용 예:
//   uint8 bytes[ClothRenderMappingBytes];
//   WriteClothRenderMapping(mapping, bytes);
//
// 인자: out은 ClothRenderMappingBytes byte 이상이어야 한다. 스레드: 순수 함수다.
ROCKS_MESH_API void WriteClothRenderMapping(const ClothRenderMapping& mapping, uint8* out) noexcept;

// bytes의 ClothRenderMappingBytes byte를 읽는다(채움은 보지 않는다 — 검증은
// ValidateSkinnedRenderLodBulk).
//
// 사용 예(천 섹션 cloth의 at번 매핑):
//   const ClothRenderMapping mapping = ReadClothRenderMapping(
//       bytes + cloth.mappings.offset + at * ClothRenderMappingBytes);
//
// 인자: bytes는 ClothRenderMappingBytes byte 이상이어야 한다. 스레드: 순수 함수다.
ROCKS_MESH_API ClothRenderMapping ReadClothRenderMapping(const uint8* bytes) noexcept;

// bytes의 채움 4 byte(매핑 끝)가 모두 0인지다(로드 검증 — 7.7.5절).
//
// 사용 예:
//   if (!IsClothRenderMappingPaddingZero(mappingBytes)) { /* 손상 */ }
//
// 인자: bytes는 ClothRenderMappingBytes byte 이상이어야 한다. 스레드: 순수 함수다.
ROCKS_MESH_API bool IsClothRenderMappingPaddingZero(const uint8* bytes) noexcept;

} // namespace rocks
