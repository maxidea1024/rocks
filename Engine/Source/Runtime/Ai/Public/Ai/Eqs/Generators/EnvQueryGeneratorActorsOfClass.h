#pragma once

#include <Ai/DataProviders/AiDataProviderBoolValue.h>
#include <Ai/DataProviders/AiDataProviderFloatValue.h>
#include <Ai/Eqs/EnvQueryGenerator.h>
#include <Base/Guid.h>
#include <Meta/Annotations.h>

namespace rocks {

// World의 한 클래스 Actor를 item으로 내는 생성기다(UE UEnvQueryGenerator_ActorsOfClass —
// Docs/Design/AiRuntime 11.10절). 반경을 쓰면 어느 context 위치와의 거리가 반경 미만인 Actor만
// 낸다(경계 제외). 파괴 대기 Actor는 뺀다.
//
// 사용 예:
//   actors.searchedActorClass = TypeIdOf<Pawn>();
//   actors.searchRadius.defaultValue = 1500.0f;
ROCKS_CLASS()
class ROCKS_AI_API EnvQueryGeneratorActorsOfClass final : public EnvQueryGenerator {
    ROCKS_GENERATED_BODY()

public:
    explicit EnvQueryGeneratorActorsOfClass(Allocator& allocator) noexcept;

    Result<UniquePtr<EnvQueryRuntimeGenerator>>
    CreateRuntimeGenerator(EnvQueryBuildContext& context) const noexcept override;

    // 찾을 Actor 클래스 id다(UE SearchedActorClass, 기본 Actor — 추상 허용).
    ROCKS_PROPERTY(Edit, Category = "Generator", Help = "Actor class to find.")
    Guid searchedActorClass;
    // 반경 안 Actor만 낸다(UE GenerateOnlyActorsInRadius, 기본 참).
    ROCKS_PROPERTY(Edit, Category = "Generator",
                   Help = "Only actors within the search radius of the search center.")
    AiDataProviderBoolValue generateOnlyActorsInRadius;
    // 반경(cm)이다(UE SearchRadius, 기본 500).
    ROCKS_PROPERTY(Edit, Category = "Generator", Help = "Search radius.")
    AiDataProviderFloatValue searchRadius;
    // 반경 중심 context다(UE SearchCenter, 기본 Querier).
    ROCKS_PROPERTY(Edit, Category = "Generator", Help = "Context at the search center.")
    Guid searchCenter;
};

} // namespace rocks
