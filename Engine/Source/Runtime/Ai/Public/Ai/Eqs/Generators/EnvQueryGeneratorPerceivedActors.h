#pragma once

#include <Ai/DataProviders/AiDataProviderFloatValue.h>
#include <Ai/Eqs/EnvQueryGenerator.h>
#include <Base/Guid.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// listener의 perception이 아는(또는 지금 감지하는) Actor 생성기다(UE
// UEnvQueryGenerator_PerceivedActors — Docs/Design/AiRuntime 12.5절). item 형식은 Actor다. 같은
// Actor는 하나만 내고 handle 차례다.
//
// 사용 예:
//   perceived.senseToUse = names.Intern("Sight");
//   perceived.searchRadius.defaultValue = 1500.0f;
ROCKS_CLASS()
class ROCKS_AI_API EnvQueryGeneratorPerceivedActors final : public EnvQueryGenerator {
    ROCKS_GENERATED_BODY()

public:
    explicit EnvQueryGeneratorPerceivedActors(Allocator& allocator) noexcept;

    Result<UniquePtr<EnvQueryRuntimeGenerator>>
    CreateRuntimeGenerator(EnvQueryBuildContext& context) const noexcept override;

    // 이 Actor 형식(파생 포함)만 낸다(UE AllowedActorClass — 비면 모두).
    ROCKS_PROPERTY(Edit, Category = "Generator", Help = "Only actors of this class.")
    Guid allowedActorClass;
    // listener에서 이 반경(cm) 안만 낸다(UE SearchRadius — 0 이하면 제한 없음, 기본 −1).
    ROCKS_PROPERTY(Edit, Category = "Generator", Help = "Radius around the listener; <= 0 is any.")
    AiDataProviderFloatValue searchRadius;
    // listener context다(UE ListenerContext, 기본 Querier).
    ROCKS_PROPERTY(Edit, Category = "Generator", Help = "Context of the perception listeners.")
    Guid listenerContext;
    // 이 감각만 본다(UE SenseToUse — 감각 형식 이름, 비면 모든 감각).
    ROCKS_PROPERTY(Edit, Category = "Generator", Help = "Sense to use; empty uses all senses.")
    Name senseToUse;
    // 참이면 기억 포함 아는 Actor, 거짓이면 지금 감지 중인 Actor다(UE bIncludeKnownActors).
    ROCKS_PROPERTY(Edit, Category = "Generator",
                   Help = "Include known actors, not only currently perceived ones.")
    bool includeKnownActors = true;
};

} // namespace rocks
