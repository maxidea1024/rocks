#pragma once

#include <Ai/Eqs/Generators/EnvQueryGeneratorProjectedPoints.h>
#include <Base/Guid.h>
#include <Meta/Annotations.h>

namespace rocks {

// context 위치를 점 item으로 내는 생성기다(UE UEnvQueryGenerator_CurrentLocation — Docs/Design/
// AiRuntime 11.10절).
//
// 사용 예:
//   generator.queryContext = TypeIdOf<EnvQueryContextQuerier>();
ROCKS_CLASS()
class ROCKS_AI_API EnvQueryGeneratorCurrentLocation final
    : public EnvQueryGeneratorProjectedPoints {
    ROCKS_GENERATED_BODY()

public:
    explicit EnvQueryGeneratorCurrentLocation(Allocator& allocator) noexcept;

    Result<UniquePtr<EnvQueryRuntimeGenerator>>
    CreateRuntimeGenerator(EnvQueryBuildContext& context) const noexcept override;

    // 위치를 줄 context다(UE QueryContext, 기본 Querier).
    ROCKS_PROPERTY(Edit, Category = "Generator", Help = "Context whose locations become items.")
    Guid queryContext;
};

} // namespace rocks
