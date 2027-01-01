#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/HashSet.h>
#include <Core/Containers/Span.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <FoliageTools/Surface/FoliageSurfaceHit.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// 닿은 지형에 칠한 layer의 가중치를 읽는다(Docs/Design/Foliage 9.5절). 획 하나마다 새로 만든다.
// 가중치를 읽지 못한 지형 컴포넌트는 다시 묻지 않는다. 물을 때마다 지형이 Warning을 남기기
// 때문이다.
//
// 사용 예:
//   auto weight = weights.Largest(hit, rules.InclusionLayers());
//   if (weight && weight.Value() && !rules.AcceptsInclusionWeight(*weight.Value(), random)) {
//       return; // 이 식생이 자라지 않는 곳이다
//   }
//
// 수명: world를 빌린다. 스레드: World의 게임 스레드 전용이다.
class ROCKS_FOLIAGETOOLS_API FoliageTerrainWeights {
public:
    explicit FoliageTerrainWeights(World& world) noexcept;

    FoliageTerrainWeights(const FoliageTerrainWeights&) = delete;
    FoliageTerrainWeights& operator=(const FoliageTerrainWeights&) = delete;

    // 닿은 자리에서 layers의 가중치(0–1) 가운데 가장 큰 것이다. 지형이 아닌 면이면 비움이고 이때는
    // 가중치 규칙을 보지 않는다. layers가 비었거나 읽지 못한 자리는 0이다. 오류: 할당 실패.
    Result<Optional<float>> Largest(const FoliageSurfaceHit& hit,
                                    Span<const AssetId> layers) noexcept;

private:
    World* world_;
    HashSet<ObjectHandle> unreadable_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
