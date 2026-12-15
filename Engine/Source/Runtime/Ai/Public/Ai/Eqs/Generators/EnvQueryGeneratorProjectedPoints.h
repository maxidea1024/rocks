#pragma once

#include <Ai/Eqs/EnvQueryGenerator.h>
#include <Meta/Annotations.h>

namespace rocks {

// 점을 만들어 navmesh에 투영하는 생성기의 기반이다(UE UEnvQueryGenerator_ProjectedPoints —
// Docs/Design/AiRuntime 11.10절). item 형식은 Point다. 투영 설정(projectionData·
// navDataOverrideContext)과 투영은 AI8b가 더한다 — 그 전까지 파생은 UE 투영 None과 같다.
//
// 사용 예(파생 생성기 몸):
//   ProjectAndFilterNavPoints(points, query);
//   StoreNavPoints(points, query);
ROCKS_CLASS(Abstract)
class ROCKS_AI_API EnvQueryGeneratorProjectedPoints : public EnvQueryGenerator {
    ROCKS_GENERATED_BODY()

public:
    explicit EnvQueryGeneratorProjectedPoints(Allocator& allocator) noexcept
        : EnvQueryGenerator(allocator) {
    }
};

} // namespace rocks
