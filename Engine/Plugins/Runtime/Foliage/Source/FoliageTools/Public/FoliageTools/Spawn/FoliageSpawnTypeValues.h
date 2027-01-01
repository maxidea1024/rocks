#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Math/Interval.h>
#include <Core/Result.h>
#include <Curves/TangentCurve.h>
#include <Foliage/FoliageAllocator.h>
#include <Object/AssetId.h>
#include <Object/ObjectAccessContext.h>

namespace rocks {

class FoliageType;
class ObjectRegistry;

// 숲을 퍼뜨리는 계산에 쓰는 식생 한 종류의 값이다(Docs/Design/Foliage 13.2절). 에셋의 사본이라 다른
// 스레드에서 읽을 수 있고, 계산하는 동안 에셋을 고쳐도 바뀌지 않는다.
//
// 사용 예:
//   auto values = FoliageSpawnTypeValues::Capture(registry, access, id, type);
//   const float grown = values.Value().ScaleAt(values.Value().maxAge);
//
// 스레드: Capture는 에셋 객체 Registry의 소유 스레드 전용이다. 그 뒤의 읽기는 아무 스레드에서나
// 한다.
struct ROCKS_FOLIAGETOOLS_API FoliageSpawnTypeValues {
    // type의 값을 베낀다. registry와 access는 type이 있는 Registry의 것이다. 오류: 쓸 수 없는 값
    // InvalidArgument(FoliageType::ValidateProcedural), 커브 에셋을 읽지 못함, 할당 실패.
    static Result<FoliageSpawnTypeValues> Capture(ObjectRegistry& registry,
                                                  const ObjectAccessContext& access,
                                                  const AssetId& asset,
                                                  const FoliageType& type) noexcept;

    // age일 때의 배율이다. 커브의 값은 0–1로 자른다. maxAge가 0이면 다 자란 배율이다.
    float ScaleAt(float age) const noexcept;

    // 볼륨의 가운데에서 distance(0–1)만큼 떨어진 식물을 남길 확률(0–1)이다. 감쇠를 쓰지 않으면
    // 1이다. 커브에 키가 없으면 1에서 0으로 가는 직선이다.
    float KeepChanceAt(float distance) const noexcept;

    // steps번 자란 뒤의 나이다. maxAge를 넘는 걸음은 세지 않는다. steps가 0 이하면 그대로다.
    float AgeAfter(float age, int32 steps) const noexcept;

    // 배율 1에서 다른 식생과 부딪힐 수 있는 가장 큰 반지름이다(충돌과 그늘 가운데 큰 쪽).
    float ReachRadius() const noexcept;

    // 다 자랐을 때의 그 반지름이다. 어느 식물도 이보다 크지 않다.
    double LargestReach() const noexcept;

    // 한 변이 tileSize(cm)인 타일에 처음 뿌리는 씨앗의 수다.
    uint64 SeedCount(double tileSize) const noexcept;

    // 다른 식물이 다 자란 뒤 그 그늘에 뿌리는 종류인지다.
    bool StartsInShade() const noexcept {
        return canGrowInShade && spawnsInShade;
    }

    AssetId asset;
    float collisionRadius = 0.0f;
    float shadeRadius = 0.0f;
    int32 numSteps = 0;
    float initialSeedDensity = 0.0f;
    float averageSpreadDistance = 0.0f;
    float spreadVariance = 0.0f;
    int32 seedsPerStep = 0;
    int32 distributionSeed = 0;
    float maxInitialSeedOffset = 0.0f;
    bool canGrowInShade = false;
    bool spawnsInShade = false;
    float maxInitialAge = 0.0f;
    float maxAge = 0.0f;
    float overlapPriority = 0.0f;
    Interval<float> proceduralScale{1.0f, 1.0f};
    // 키가 없으면 나이에 비례한다.
    TangentCurve scaleCurve{FoliageAllocator()};
    bool useFalloffCurve = false;
    TangentCurve falloffCurve{FoliageAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
