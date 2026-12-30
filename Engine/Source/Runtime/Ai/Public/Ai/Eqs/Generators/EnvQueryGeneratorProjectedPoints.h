#pragma once

#include <Ai/Eqs/EnvQueryGenerator.h>
#include <Ai/Eqs/EnvTraceData.h>
#include <Base/Guid.h>
#include <Meta/Annotations.h>

namespace rocks {

// 점을 만들어 navmesh·충돌에 투영하는 생성기의 기반이다(UE UEnvQueryGenerator_ProjectedPoints —
// Docs/Design/AiRuntime 11.10·12.5절). item 형식은 Point다. 만든 점은 projectionData로
// 투영하고(Navigation·Geometry), 투영하지 못한 점은 뺀다. navigation이 없는 World는 그대로 둔다.
//
// 사용 예(투영 끄기):
//   grid.projectionData.traceMode = EnvQueryTrace::None;
ROCKS_CLASS(Abstract)
class ROCKS_AI_API EnvQueryGeneratorProjectedPoints : public EnvQueryGenerator {
    ROCKS_GENERATED_BODY()

public:
    // 투영 기본값은 UE와 같다(Navigation, extentX 0, 위·아래 1024).
    explicit EnvQueryGeneratorProjectedPoints(Allocator& allocator) noexcept;

    // 점 투영 설정이다(UE ProjectionData).
    ROCKS_PROPERTY(Edit, Category = "Projection", Help = "How generated points are projected.")
    EnvTraceData projectionData;
    // navmesh를 고르는 context다(UE NavDataOverrideContext — 비면 querier agent).
    ROCKS_PROPERTY(Edit, Category = "Projection",
                   Help = "Context that picks the navigation data; empty uses the querier.")
    Guid navDataOverrideContext;
};

} // namespace rocks
