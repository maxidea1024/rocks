#pragma once

#include <Ai/DataProviders/AiDataProviderBoolValue.h>
#include <Ai/DataProviders/AiDataProviderFloatValue.h>
#include <Ai/Eqs/EnvQueryTest.h>
#include <Ai/Eqs/EnvTraceData.h>
#include <Base/Guid.h>
#include <Meta/Annotations.h>

namespace rocks {

// item과 context 사이 물리 trace 시험이다(UE UEnvQueryTest_Trace — Docs/Design/AiRuntime 12.6절).
// 값은 막는 hit가 있는지(bool)다. context·item Actor는 trace에서 뺀다.
//
// 사용 예(보이는 item만):
//   trace.boolValue.defaultValue = false; // hit 없음을 바란다
//   trace.contextHeightOffset.defaultValue = 80.0f;
ROCKS_CLASS()
class ROCKS_AI_API EnvQueryTestTrace final : public EnvQueryTest {
    ROCKS_GENERATED_BODY()

public:
    explicit EnvQueryTestTrace(Allocator& allocator) noexcept;

    Result<UniquePtr<EnvQueryRuntimeTest>>
    CreateRuntimeTest(EnvQueryBuildContext& context) const noexcept override;

    // trace 설정이다(UE TraceData — 물리 전용, 기본 GeometryByChannel Visibility).
    ROCKS_PROPERTY(Edit, Category = "Trace", Help = "Trace settings.")
    EnvTraceData traceData;
    // 참이면 context → item, 거짓이면 item → context로 trace한다(UE TraceFromContext).
    ROCKS_PROPERTY(Edit, Category = "Trace", Help = "Trace from the context to the item.")
    AiDataProviderBoolValue traceFromContext;
    // item 위치 Z에 더하는 값(cm)이다(UE ItemHeightOffset).
    ROCKS_PROPERTY(Edit, Category = "Trace", Help = "Z offset from the item.")
    AiDataProviderFloatValue itemHeightOffset;
    // context 위치 Z에 더하는 값(cm)이다(UE ContextHeightOffset).
    ROCKS_PROPERTY(Edit, Category = "Trace", Help = "Z offset from the context.")
    AiDataProviderFloatValue contextHeightOffset;
    // trace 끝 context다(UE Context, 기본 Querier).
    ROCKS_PROPERTY(Edit, Category = "Trace", Help = "Context at the other end of the trace.")
    Guid context;
};

} // namespace rocks
