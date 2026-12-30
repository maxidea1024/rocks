#pragma once

#include <Ai/Eqs/EnvOverlapData.h>
#include <Ai/Eqs/EnvQueryTest.h>
#include <Meta/Annotations.h>

namespace rocks {

// item 자리의 겹침 시험이다(UE UEnvQueryTest_Overlap — Docs/Design/AiRuntime 12.6절). 값은
// 겹침(또는 onlyBlockingHits면 막는 겹침)이 있는지(bool)다. item Actor는 뺀다.
//
// 사용 예(빈 자리만):
//   overlap.overlapData.overlapShape = EnvOverlapShape::Sphere;
//   overlap.overlapData.extentX = 40.0f;
//   overlap.boolValue.defaultValue = false;
ROCKS_CLASS()
class ROCKS_AI_API EnvQueryTestOverlap final : public EnvQueryTest {
    ROCKS_GENERATED_BODY()

public:
    explicit EnvQueryTestOverlap(Allocator& allocator) noexcept;

    Result<UniquePtr<EnvQueryRuntimeTest>>
    CreateRuntimeTest(EnvQueryBuildContext& context) const noexcept override;

    // 겹침 설정이다(UE OverlapData).
    ROCKS_PROPERTY(Edit, Category = "Overlap", Help = "Overlap settings.")
    EnvOverlapData overlapData;
};

} // namespace rocks
