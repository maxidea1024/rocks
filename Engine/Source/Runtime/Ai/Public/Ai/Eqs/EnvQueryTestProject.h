#pragma once

#include <Ai/Eqs/EnvQueryTest.h>
#include <Ai/Eqs/EnvTraceData.h>
#include <Meta/Annotations.h>

namespace rocks {

// item을 navmesh·충돌에 투영할 수 있는지 보는 bool 시험이다(UE UEnvQueryTest_Project —
// Docs/Design/AiRuntime 12.6절). Point item은 투영한 자리로 값을 바꾸고, Actor item은 검사만 한다.
//
// 사용 예:
//   project.projectionData.projectDown = 300.0f;
//   project.boolValue.defaultValue = true; // 투영되는 item만 남긴다
ROCKS_CLASS()
class ROCKS_AI_API EnvQueryTestProject final : public EnvQueryTest {
    ROCKS_GENERATED_BODY()

public:
    explicit EnvQueryTestProject(Allocator& allocator) noexcept;

    Result<UniquePtr<EnvQueryRuntimeTest>>
    CreateRuntimeTest(EnvQueryBuildContext& context) const noexcept override;

    // 투영 설정이다(UE ProjectionData — 기본 Navigation, extentX 0).
    ROCKS_PROPERTY(Edit, Category = "Projection", Help = "How items are projected.")
    EnvTraceData projectionData;
};

} // namespace rocks
