#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.h>

// 천 계산 값 byte다(Docs/Design/ClothSimulation 8.10절 — 스킨 메시 너겟 part 2). 비싼 계산(자기
// 충돌 정점·tether·LOD 전환 자료)과 천마다 매핑 퇴화 여부를 담는다.
namespace rocks {

// 천 계산 값 byte의 형식 버전이다(배치가 바뀌면 올린다 — 스킨 메시 너겟 정체성 버전도 바꾼다).
inline constexpr uint32 ClothCookedValuesVersion = 1;

// cloths(쿠킹 천 값 — ClothingData는 ObjectRef를 담아 옮길 수 없으므로 포인터로 받는다)의 LOD마다
// selfCollisionVertices·euclideanTethers·geodesicTethers·
// transitionUpSkinData·transitionDownSkinData와 천마다 mappingDegenerate(같은 길이)를 out에
// 쓴다(out을 비우고 채운다 — little-endian). 배치: 버전, 천 수, 천마다 LOD 수·LOD 값(정점 수와
// int32, tether 수와 (int32, int32, float)·묶음 수와 uint32 — Euclidean 다음 geodesic, 전환 매핑
// 수와 64 byte — 위 다음 아래)·퇴화 여부 uint8.
//
// 사용 예(쿠킹 처리기 — Put 값의 part 2):
//   Array<uint8> part(allocator);
//   if (auto written = WriteClothCookedValues(clothPointers.View(), degenerate.View(), part);
//       !written) {
//       ...
//   }
//
// 오류: 두 길이가 다르거나 null 천이 있거나 목록 수가 uint32를 넘음 InvalidArgument, 할당 실패
// OutOfMemory. 실패하면 out은 비어 있다.
ROCKS_MESHTOOLS_API Result<void> WriteClothCookedValues(Span<const ClothingData* const> cloths,
                                                        Span<const bool> mappingDegenerate,
                                                        Array<uint8>& out) noexcept;

// bytes를 읽어 cloths의 같은 칸을 바꾸고 천마다 퇴화 여부를 mappingDegenerate에 쓴다(비우고
// 채운다). cloths는 원본에서 복사한 쿠킹 천 값이고, byte의 천 수·천마다 LOD 수가 그것과 같아야
// 한다(번호 범위 같은 값의 뜻은 호출자가 ValidateClothingData로 본다).
//
// 사용 예(쿠킹 처리기 — 적중 값의 part 2):
//   if (auto read = ReadClothCookedValues(got.values[2].bytes.View(), clothPointers.View(),
//                                         degenerate);
//       !read) { /* CorruptData면 미적중으로 다룬다 */ }
//
// 오류: null 천 InvalidArgument, 크기·버전·천 수·LOD 수가 맞지 않음, 목록 수가 남은 byte보다 큼,
// 퇴화 값이 0·1이 아님, 매핑 채움이 0이 아님, 끝에 남는 byte — 모두 CorruptData, 할당 실패
// OutOfMemory. 실패하면 cloths의 앞 칸 일부가 바뀌어 있을 수 있다(버린다).
ROCKS_MESHTOOLS_API Result<void> ReadClothCookedValues(Span<const uint8> bytes,
                                                       Span<ClothingData* const> cloths,
                                                       Array<bool>& mappingDegenerate) noexcept;

} // namespace rocks
