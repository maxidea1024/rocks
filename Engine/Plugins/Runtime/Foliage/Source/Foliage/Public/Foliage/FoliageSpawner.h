#pragma once

#include <AssetRuntime/Package.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Foliage/FoliageType.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

// 숲 하나를 정하는 에셋이다(Docs/Design/Foliage 13.2절 — UE UProceduralFoliageSpawner). 어떤 식생이
// 섞여 자라는지와 난수의 seed를 갖는다. 레벨에 FoliageVolume을 놓고 이 에셋을 고르면, 단추 하나로
// 볼륨 안의 땅에 숲이 심긴다. 같은 에셋은 언제나, 어느 볼륨에서나 이어지는 한 숲이다.
//
// 편집기 전용이다. 게임에는 심은 식생만 실린다.
//
// 스레드: 에셋 객체 Registry의 소유 스레드(게임 스레드) 전용이다.
ROCKS_CLASS(EditorOnly)
class ROCKS_FOLIAGE_API FoliageSpawner final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    static constexpr float MinTileSize = 1000.0f;
    static constexpr float MaxTileSize = 100000.0f;
    static constexpr int32 MaxUniqueTiles = 100;

    explicit FoliageSpawner(Allocator& allocator) noexcept;

    // 값이 쓸 수 있는 범위인지다. 타입은 보지 않는다. 오류: 위 상수를 벗어난 값 InvalidArgument.
    Result<void> ValidateValues() const noexcept;

    ROCKS_PROPERTY(Edit, Category = "Procedural Foliage Spawner",
                   Help = "Foliage types that grow in this forest.")
    Array<SoftObjectRef<FoliageType>> foliageTypes;
    ROCKS_PROPERTY(Edit, Category = "Procedural Foliage Spawner",
                   Help = "Seed of the forest. The same seed always grows the same forest.")
    int32 randomSeed = 42;
    ROCKS_PROPERTY(Edit, Category = "Procedural Foliage Spawner", Min = 1000, Max = 100000,
                   Units = "Centimeters",
                   Help = "Side of the square tiles that are simulated and laid out side by side.")
    float tileSize = 10000.0f;
    ROCKS_PROPERTY(Edit, Category = "Procedural Foliage Spawner", Min = 1, Max = 100,
                   Help = "Number of different tiles. More tiles repeat less but take longer to "
                          "simulate.")
    int32 numUniqueTiles = 10;
};

} // namespace rocks
