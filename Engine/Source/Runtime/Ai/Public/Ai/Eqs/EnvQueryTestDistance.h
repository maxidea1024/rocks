#pragma once

#include <Ai/Eqs/EnvQueryTest.h>
#include <Base/Guid.h>
#include <Meta/Annotations.h>

namespace rocks {

// item과 context 사이 거리 시험이다(UE UEnvQueryTest_Distance — Docs/Design/AiRuntime 11.11절).
// 위치 item(VectorBase)만 받고 비용은 Low다. 거리는 double로 재고 float로 바꾼다.
//
// 사용 예:
//   distance.testMode = EnvTestDistanceMode::Distance2D;
//   distance.distanceTo = TypeIdOf<EnvQueryContextQuerier>();
ROCKS_CLASS()
class ROCKS_AI_API EnvQueryTestDistance final : public EnvQueryTest {
    ROCKS_GENERATED_BODY()

public:
    explicit EnvQueryTestDistance(Allocator& allocator) noexcept;

    Result<UniquePtr<EnvQueryRuntimeTest>>
    CreateRuntimeTest(EnvQueryBuildContext& context) const noexcept override;

    // 재는 축이다(UE TestMode, 기본 Distance3D).
    ROCKS_PROPERTY(Edit, Category = "Distance", Help = "Axis the distance is measured on.")
    EnvTestDistanceMode testMode = EnvTestDistanceMode::Distance3D;
    // 거리를 잴 context다(UE DistanceTo, 기본 Querier).
    ROCKS_PROPERTY(Edit, Category = "Distance", Help = "Context the distance is measured to.")
    Guid distanceTo;
};

} // namespace rocks
