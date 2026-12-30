#pragma once

#include <Base/Types.h>
#include <Collision/BodyMaterial.h>
#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/Shapes.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {

// 우세 layer가 없는 충돌 정점 값이다(UE DominantLayerData의 255).
inline constexpr uint8 TerrainCollisionNoDominantLayer = 255;

// 충돌 component 하나가 가질 수 있는 칠 layer 수 상한이다. 칸 재질 255는 구멍으로 예약되어 있어
// 재질 테이블(layer 재질 + 기본 재질)가 255칸을 넘지 않게 한다(Docs/Design/Terrain 4.6절 1).
inline constexpr usize TerrainCollisionMaxLayerInfos = 254;

// 지형 머티리얼의 PhysicalMaterial 출력이 정하는 물리 머티리얼 수 상한이다(4.7절 — UE
// LandscapePhysicalMaterial의 16).
inline constexpr usize TerrainCollisionMaxOutputMaterials = 16;

// 재질 테이블 칸 수 상한이다(번호 0–254 — 255는 구멍).
inline constexpr usize TerrainCollisionMaxMaterials = 255;

// 지형 충돌 component의 데이터다(Docs/Design/Terrain 4.6절 1 — UE
// ULandscapeHeightfieldCollisionComponent의 CollisionSizeQuads·CollisionScale·
// SimpleCollisionSizeQuads·CachedLocalBox·ComponentLayerInfos와 에디터 bulk CollisionHeightData·
// DominantLayerData, 쿠킹 재질 CookedPhysicalMaterials). 모두 리플렉션 밖 값이라 Transaction이
// 기록하지 않는다(UE 데이터 갱신도 기록하지 않는다). 에디터는 병합 처리가 만들고(TerrainTools
// TerrainCollisionBuild), 게임은 쿠킹 데이터가 채운다(9.7.4절).
//
// 배열은 모두 행 우선이다. 높이는 2.1절 부호(로컬 높이 = (h − 32768) / 128)이고, 칸 (x, y)의 재질과
// 구멍은 데이터를 만들 때 그 칸 왼쪽 위 정점의 우세 layer와 머티리얼 출력 번호로 정해
// cellMaterials에 풀어 둔다. body는 cellMaterials·materials만 읽는다(에셋을 읽지 않는다).
//
// 사용 예(평지 한 칸, 칠 layer 없음, 엔진 기본 재질):
//   TerrainCollisionData data(allocator);
//   data.collisionSizeQuads = 1;
//   (void)data.heights.TryResize(4);            // 값은 32768(0 cm)로 채운다
//   (void)data.cellMaterials.TryPushBack(0);
//   (void)data.materials.TryPushBack(BodyMaterial{});
//   const bool valid = data.Validate().IsOk();  // true
struct ROCKS_TERRAIN_API TerrainCollisionData {
    explicit TerrainCollisionData(Allocator& allocator) noexcept
        : heights(allocator), componentLayerInfos(allocator), dominantLayers(allocator),
          simpleHeights(allocator), simpleDominantLayers(allocator), outputMaterials(allocator),
          outputNumbers(allocator), simpleOutputNumbers(allocator), cellMaterials(allocator),
          materials(allocator) {
    }

    // 복잡 형상의 한 변 칸 수다(UE CollisionSizeQuads — 1 이상).
    int32 collisionSizeQuads = 0;

    // component quad 하나에 대한 충돌 칸 크기다(UE CollisionScale = ComponentSizeQuads /
    // CollisionSizeQuads, 양수 유한).
    float collisionScale = 1.0f;

    // 단순 형상의 한 변 칸 수다(UE SimpleCollisionSizeQuads — 0은 단순 형상을 따로 두지 않음,
    // 아니면 collisionSizeQuads보다 작다).
    int32 simpleCollisionSizeQuads = 0;

    // 짝 TerrainComponent의 로컬 bounds 사본이다(UE CachedLocalBox — LandscapeEdit.cpp:1733).
    // 유한하고 축마다 min <= max다(Box::IsValid — 기본값은 원점 점 상자).
    Box<double> cachedLocalBox{};

    // 복잡 형상 정점 높이다((collisionSizeQuads + 1)²).
    Array<uint16> heights;

    // 우세 layer 번호가 가리키는 칠 layer info다(UE ComponentLayerInfos — soft 참조 에셋의 id,
    // null이 아니고 TerrainCollisionMaxLayerInfos 이하).
    Array<AssetId> componentLayerInfos;

    // 복잡 형상 정점의 우세 layer다(heights와 같은 길이 또는 비움 — 칠 layer 없음. 값은
    // componentLayerInfos 번호 또는 TerrainCollisionNoDominantLayer).
    Array<uint8> dominantLayers;

    // 단순 형상 정점 높이·우세 layer다((simpleCollisionSizeQuads + 1)², 단순 형상이 없으면 비움).
    // simpleDominantLayers는 dominantLayers가 비면 함께 빈다(UE는 한 bulk에 이어 둔다).
    Array<uint16> simpleHeights;
    Array<uint8> simpleDominantLayers;

    // 지형 머티리얼의 PhysicalMaterial 출력이 정한 물리 머티리얼이다(4.7절 — 출력 번호 순서,
    // TerrainCollisionMaxOutputMaterials 이하). 빈 id는 지형의 기본 재질이다. 머티리얼이 정하지
    // 않으면 비어 있다.
    Array<AssetId> outputMaterials;

    // 형상 정점마다 outputMaterials의 자리 + 1이다(0은 지형의 기본 재질). outputMaterials가 있으면
    // heights·simpleHeights와 같은 길이이고, 구멍이 아닌 칸의 재질을 우세 layer 대신 정한다. 없으면
    // 비어 있다.
    Array<uint8> outputNumbers;
    Array<uint8> simpleOutputNumbers;

    // 이 데이터를 만들 때 쓴 충돌 map의 해시다(TerrainStoredGrassMap::CollisionHash). 쓰지 않았으면
    // 0이다. 에디터가 저장된 map과 견줘 충돌을 다시 만들지 정한다.
    ContentHash mapHash{};

    // 칸 재질 번호다: 복잡 칸 collisionSizeQuads² 뒤에 단순 칸 simpleCollisionSizeQuads²(UE
    // ResolveMaterials 순서). 값은 materials 번호이고 HeightfieldHoleMaterial(255)은 구멍이다.
    Array<uint8> cellMaterials;

    // 칸 재질 테이블이다(UE UsedChaosMaterials — 재질이 처음 나온 순서,
    // TerrainCollisionMaxMaterials 이하). BodyMaterial::source가 물리 재질 에셋 id이고 빈 id는 엔진
    // 기본 재질이다.
    Array<BodyMaterial> materials;

    // 복잡 칸 수(collisionSizeQuads²)와 단순 칸 수(simpleCollisionSizeQuads²)다.
    usize ComplexCellCount() const noexcept;
    usize SimpleCellCount() const noexcept;

    // 위 규칙을 모두 지키는지다. 오류: 하나라도 어기면 InvalidArgument.
    Result<void> Validate() const noexcept;

    // 값이 모두 같은지다(병합이 바뀌지 않은 데이터를 다시 넣지 않게 — Validate를 지난 값이라
    // NaN이 없어 실수는 == 비교다).
    bool SameAs(const TerrainCollisionData& other) const noexcept;
};

} // namespace rocks
