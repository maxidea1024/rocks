#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Result.h>
#include <Terrain/Components/TerrainCollisionData.h>
#include <TerrainTools/Collision/TerrainCollisionBuildInput.h>
#include <TerrainTools/Collision/TerrainCollisionSizes.h>
#include <TerrainTools/Collision/TerrainCollisionSource.h>
#include <TerrainTools/RenderData/TerrainComponentTexels.h>

namespace rocks {

// 병합 결과에서 지형 충돌 component 데이터를 만든다(Docs/Design/Terrain 4.6절 4 — UE
// LandscapeEdit.cpp UpdateCollisionHeightData·UpdateCollisionLayerData와 LandscapeCollision.cpp
// GenerateCollisionData의 칸 재질 정하기). 같은 입력·같은 소스 답이면 늘 같은 데이터다.
//
// 만드는 값:
// - 크기: Sizes(mip clamp, FCollisionSize, collisionScale).
// - 높이: heightmap mip 사슬의 collision mip을 subsection 행 우선으로 읽는다(공유 경계는 뒤
//   subsection이 덮는다). mip 0은 병합 높이와 같다.
// - 우세 layer: 후보(빈 id가 아닌 layer)의 weight mip으로 정점마다 정한다. 구멍 layer는
//   weight > 170이면 이기고, 다른 layer는 지금 우세 weight보다 크고 uint8(최소 weight × 255)
//   이상이면 이긴다. 후보가 없으면 componentLayerInfos·우세 layer를 비운다.
// - 단순 형상: 단순 mip > 복잡 mip일 때만 같은 식으로 만든다.
// - 머티리얼이 옮긴 높이(4.7절): map의 차이를 그 정점의 자리에서 bilinear로 읽어 더하고 0–65535로
//   자른다. 자리는 정수 비라 이웃한 component의 가장자리가 같다.
// - 머티리얼 출력 번호: 가장 가까운 component 정점의 번호다. 목록과 함께 둔다.
// - 칸 재질·재질 테이블: 복잡 다음 단순 칸을 행 우선으로 훑어 왼쪽 위 정점으로 정한다. 우세 layer가
//   구멍이면 255다. 번호가 있으면 그 물리 재질 → proxy 기본 → 엔진 기본이고, 없으면 layer 물리 재질
//   → proxy 기본 → 엔진 기본이다. 재질 id는 처음 나온 순서로 테이블에 더한다(UE AddUnique).
//
// 사용 예(병합 처리 — 임시 데이터에 만들고 바뀌었으면 짝에 넣는다):
//   TerrainCollisionData built(allocator);
//   if (auto made = TerrainCollisionBuild::Build(input, source, built); !made) {
//       return made.Error();                  // 짝 데이터는 그대로다
//   }
//   const TerrainCollisionData* current = collision.CollisionData();
//   if (current == nullptr || !built.SameAs(*current)) {
//       (void)collision.SetCollisionData(Move(built));
//   }
//
// 병행: 상태가 없다. 소스는 부른 스레드에서만 불린다.
struct ROCKS_TERRAINTOOLS_API TerrainCollisionBuild {
    // 충돌 mip 상한 CeilLogTwo(subsectionSizeQuads + 1) − 1이다(UE LandscapeEdit.cpp:5389).
    // texels는 Create가 만든 값이어야 한다(무효 값이면 0).
    static int32 MaxMipLevel(const TerrainComponentTexels& texels) noexcept;

    // proxy mip 저장 값에서 형상 크기를 정한다(clamp 포함 — 저장 값은 바꾸지 않는다). texels는
    // Create가 만든 값이어야 한다(무효 값이면 mip·크기·collisionScale이 모두 0이다 — 형상이
    // 없다).
    static TerrainCollisionSizes Sizes(const TerrainComponentTexels& texels,
                                       int32 collisionMipLevel,
                                       int32 simpleCollisionMipLevel) noexcept;

    // input으로 out을 채운다. out의 이전 값은 버린다.
    // 소스: 후보 layer마다 FindLayer(구멍 layer 제외), 테이블의 빈 id가 아닌 물리 재질마다
    // FindBodyMaterial을 한 번 부른다. FindBodyMaterial 실패·잘못된 값은 그 항목만 BodyMaterial{}로
    // 두고 Warning(PhysMaterialUnresolved)을 남긴다. Warning에는 재질 id만 있으므로 부르는 쪽이
    // component를 알리는 LogContextScope를 둔다. 만들 때마다 다시 남긴다(병합마다 되풀이된다).
    // 실패: 무효 texels·사슬 길이·평면 길이·map의 크기가 다름, 최소 weight가 유한한 [0, 1] 밖,
    // 후보(빈 id 제외)가 254개 초과는 InvalidArgument, FindLayer 실패는 그 오류, 만든 데이터가
    // TerrainCollisionData::Validate를 어기면 그 오류, 할당 실패는 OutOfMemory. 실패하면 out은 쓰지
    // 않는다(일부만 채워졌을 수 있다).
    static Result<void> Build(const TerrainCollisionBuildInput& input,
                              TerrainCollisionSource& source, TerrainCollisionData& out) noexcept;

    // 이미 만든 data의 우세 layer와 머티리얼 출력 번호에서 칸 재질과 재질 테이블만 다시 만든다.
    // 규칙은 Build와 같다. layer info나 물리 재질을 고친 뒤 높이와 우세 layer를 다시 만들지 않고
    // 지금 값을 얻는다(쿠킹 — 9.7.4절). 우세 layer를 정하는 최소 weight의 변경은 다시 병합해야
    // 반영된다. 소스: 구멍이 아닌 componentLayerInfos마다 FindLayer, 재질마다 FindBodyMaterial을 한
    // 번 부른다. 실패: data가 Validate를 어김 InvalidArgument, FindLayer의 오류, 할당 실패.
    // 실패하면 cellMaterials와 materials는 쓰지 않는다.
    static Result<void> RebuildMaterials(TerrainCollisionData& data,
                                         const AssetId& defaultPhysicalMaterial,
                                         TerrainCollisionSource& source) noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
