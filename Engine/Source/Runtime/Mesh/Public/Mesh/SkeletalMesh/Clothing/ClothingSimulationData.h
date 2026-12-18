#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Mesh/SkeletalMesh/Clothing/ClothConfig.h>
#include <Mesh/SkeletalMesh/Clothing/ClothSharedConfig.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingLod.h>

// 천 하나의 실행 사본이다(Docs/Design/ClothSimulation 13.3.14절 — CXD52). ClothingData의 실행
// 칸만 같은 이름으로 든 일반 구조체다. 리플렉션 타입이 아니고 ObjectRef가 없어 옮길 수 있고,
// 강한 참조를 담지 못하는 NATIVE 멤버(컴포넌트 로드 사본)가 값으로 들 수 있다.
//
// 사용 예:
//   ClothingSimulationData copy(allocator);
//   if (auto copied = CopyClothingSimulationData(mesh.clothing[i], copy); !copied) {
//       return copied;
//   }
//   auto added = solver.AddCloth(copy, frame, nullptr);
//
// 수명: 할당기는 이 값보다 오래 살아야 한다. 스레드: 다 만든 뒤에는 여러 스레드가 읽어도 된다.
namespace rocks {

struct ClothingSimulationData {
    explicit ClothingSimulationData(Allocator& allocator) noexcept
        : lods(allocator), lodMap(allocator), usedBoneNames(allocator), usedBoneIndices(allocator) {
    }

    // 메시 안에서 유일한 천 이름이다(ClothingData::name).
    Name name;
    ClothConfig config;
    ClothSharedConfig sharedConfig;
    // EditorOnly 칠한 map은 비어 있다(실행에 쓰지 않는다).
    Array<ClothingLod> lods;
    // 메시 LOD마다 천 LOD 번호다(ClothNoLod = 쓰지 않음).
    Array<int32> lodMap;
    Array<Name> usedBoneNames;
    Array<int32> usedBoneIndices;
    // 시뮬레이션 출력 공간의 본이다(메시 본 번호).
    int32 referenceBoneIndex = 0;
};

} // namespace rocks
