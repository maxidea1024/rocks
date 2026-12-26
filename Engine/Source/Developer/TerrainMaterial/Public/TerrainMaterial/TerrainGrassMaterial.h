#pragma once

#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainMaterial/TerrainGrassMaterialOutput.h>

namespace rocks {

struct MaterialCookGatherContext;

// 지형 머티리얼 하나에서 읽은 grass와 물리 머티리얼 정보다(Docs/Design/Terrain 6.8.2절·4.7절).
// 에디터의 grass map 만들기와 지형 쿠커가 같은 함수로 읽어, 둘이 구한 생성 키가 같다.
//
// 사용 예:
//   auto grass = TerrainGrassMaterial::Read(gather, material);
//   if (grass && !grass.Value().outputs.IsEmpty()) {
//       auto key = TerrainGrassMapKey({editData, grass.Value().hash, bakesHeight});
//   }
struct ROCKS_TERRAINMATERIAL_API TerrainGrassMaterial {
    // 해시의 판이다. 해시에 드는 것이나 순서를 고치면 올린다: 저장한 grass map이 모두 낡은 것이
    // 되고, 쿠킹 키에 들어 이미 쿠킹한 레벨도 다시 본다.
    static constexpr uint32 HashVersion = 1;

    // 머티리얼, 부모 사슬, 쓰는 함수와 aggregate의 값과 그래프의 해시다. 노드의 자리와 주석,
    // 텍스처와 grass 종류 같은 다른 에셋의 내용은 들지 않는다. 같은 머티리얼은 실행과 플랫폼이
    // 달라도 같다.
    ContentHash hash{};
    // grass 이름과 종류다. 비면 이 머티리얼은 grass를 내지 않는다. 이름은 겹치지 않는다(노드에
    // 겹쳐 적었으면 앞의 것).
    Array<TerrainGrassMaterialOutput> outputs{TerrainAllocator()};
    // PhysicalMaterialOutput 노드의 물리 머티리얼이다. 차례가 셰이더의 custom 출력 번호이고
    // MaxTerrainPhysicalMaterialOutputInputs개까지다. 정하지 않은 입력은 null이다. 노드가 없거나
    // 읽을 수 없거나 모두 null이면 비어 있다: 이 머티리얼은 충돌의 물리 머티리얼을 정하지 않는다.
    Array<AssetId> physicalMaterials{TerrainAllocator()};

    // material은 Material이나 MaterialInstance 에셋이고, 참조한 함수는 context.opener로 연다.
    // context.registry의 스레드에서 그 접근 범위 안에서 부른다. 부모 사슬이 머티리얼에 닿지 않는
    // instance(부모를 정하지 않았거나 잃음)는 엔진 기본 머티리얼로 그리므로 빈 결과다(해시 0).
    //
    // 오류: 머티리얼이 아니면 TypeMismatch, context의 빈 값 InvalidArgument, 그 밖에 깨진 사슬과
    // 함수 모으기의 오류, 할당 실패 OutOfMemory.
    static Result<TerrainGrassMaterial> Read(const MaterialCookGatherContext& context,
                                             ObjectHandle material) noexcept;
};

} // namespace rocks
