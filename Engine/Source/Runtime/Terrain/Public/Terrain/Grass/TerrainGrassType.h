#pragma once

#include <AssetRuntime/Package.h>
#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Terrain/Grass/TerrainGrassVariety.h>

namespace rocks {

// 지형에 자라는 grass 한 종류다(Docs/Design/Terrain 6.8.1절 — UE ULandscapeGrassType). 지형
// 머티리얼의 Terrain Grass Output 노드가 이 에셋과 weight를 잇고, 지형이 카메라 둘레에 varieties를
// 놓는다. 지형의 grassTypeOverrides로 같은 이름의 에셋을 지형마다 바꿀 수 있다.
//
// 사용 예:
//   if (auto valid = type.Validate(); !valid) { /* 이 종류를 놓지 않는다 */ }
//   if (type.StateHash() != built.stateHash) { /* 값이 바뀌었다. 인스턴스를 다시 만든다 */ }
//
// 스레드: 에셋 객체 Registry의 소유 스레드(게임 스레드) 전용이다.
ROCKS_CLASS()
class ROCKS_TERRAIN_API TerrainGrassType final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit TerrainGrassType(Allocator& allocator) noexcept : varieties(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Grass", DisplayName = "Grass Varieties",
                   Help = "Meshes placed for this grass, each with its own density.")
    Array<TerrainGrassVariety> varieties;

    // 콘솔 변수 terrain.grass.density_scale이 밀도에 곱해지는지다. 게임 플레이에 뜻이 있는 grass는
    // 끈다.
    ROCKS_PROPERTY(Edit, Category = "Scalability",
                   Help = "Whether terrain.grass.density_scale changes the density of this grass. "
                          "Turn it off for grass that matters to the game.")
    bool enableDensityScaling = true;

    // 모든 variety가 범위 안인지다. 오류: 첫 어긋난 variety의 오류.
    Result<void> Validate() const noexcept;

    // 인스턴스를 만드는 데 쓰는 모든 값의 해시다(UE StateHash). 같은 값이면 어느 기계에서나 같다.
    // grass map은 이 값에 기대지 않는다.
    ContentHash StateHash() const noexcept;
};

} // namespace rocks
