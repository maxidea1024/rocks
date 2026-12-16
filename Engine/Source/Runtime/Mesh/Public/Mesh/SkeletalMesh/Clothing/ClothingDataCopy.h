#pragma once

#include <Base/Compiler.h>
#include <Core/Result.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.h>

// 천 데이터 깊은 복사다(Docs/Design/ClothSimulation 13.3.14절). 메시 객체는 Registry 소유 스레드
// 전용이라, 컴포넌트 로드 사본이 천 데이터를 자기 할당기로 복사해 둔다.
//
// 사용 예:
//   ClothingData copy(allocator);
//   if (auto copied = CopyClothingData(mesh.clothing[i], copy); !copied) {
//       return copied;
//   }
namespace rocks {

// from의 실행 칸을 to에 복사한다: 이름·설정 둘·LOD(시뮬레이션 메시·렌더 매핑 입력 셋·전환
// 자료)·lodMap·쓰는 본 이름·번호·기준 본. EditorOnly 칠한 map은 복사하지 않고(to의 것은 빈다),
// physicsAsset 참조는 복사하지 않는다(Registry 밖 값 — 충돌은 따로 꺼낸다). to의 배열 칸은 먼저
// 비운다.
//
// 계약: to.physicsAsset은 null이다(Registry 밖에서 새로 만든 값 — ObjectRef는 Registry만 쓴다).
//
// 오류: 할당 실패(OutOfMemory). 실패하면 to는 일부만 찬 상태다.
ROCKS_MESH_API Result<void> CopyClothingData(const ClothingData& from, ClothingData& to) noexcept;

} // namespace rocks
