#pragma once

#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainMaterial/TerrainGrassMaterialOutput.h>

namespace rocks {

struct MaterialCookGatherContext;

// 지형 머티리얼 하나에서 읽은 grass 정보다(Docs/Design/Terrain 6.8.2절). 에디터의 grass map
// 만들기와 지형 쿠커가 같은 함수로 읽어, 둘이 구한 생성 키가 같다.
//
// 사용 예:
//   auto grass = TerrainGrassMaterial::Read(gather, material);
//   if (grass && !grass.Value().outputs.IsEmpty()) {
//       auto key = TerrainGrassMapKey({editData, grass.Value().hash});
//   }
struct ROCKS_TERRAINMATERIAL_API TerrainGrassMaterial {
    // 머티리얼, 부모 사슬, 쓰는 함수의 값과 그래프의 해시다. 노드의 자리와 주석, 텍스처와 grass
    // 종류 같은 다른 에셋의 내용은 들지 않는다. 같은 머티리얼은 실행과 플랫폼이 달라도 같다.
    ContentHash hash{};
    // grass 이름과 종류다. 비면 이 머티리얼은 grass를 내지 않는다. 이름은 겹치지 않는다(노드에
    // 겹쳐 적었으면 앞의 것).
    Array<TerrainGrassMaterialOutput> outputs{TerrainAllocator()};

    // material은 Material이나 MaterialInstance 에셋이고, 참조한 함수는 context.opener로 연다.
    // context.registry의 스레드에서 그 접근 범위 안에서 부른다.
    //
    // 오류: 머티리얼이 아니면 TypeMismatch, context의 빈 값 InvalidArgument, 부모가 없는 instance
    // NotFound, 그 밖에 깨진 사슬과 함수 모으기의 오류, 할당 실패 OutOfMemory.
    static Result<TerrainGrassMaterial> Read(const MaterialCookGatherContext& context,
                                             ObjectHandle material) noexcept;
};

} // namespace rocks
