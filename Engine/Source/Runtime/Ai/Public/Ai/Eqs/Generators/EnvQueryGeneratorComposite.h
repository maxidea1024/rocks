#pragma once

#include <Ai/Eqs/EnvQueryGenerator.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefArray.h>

namespace rocks {

// 여러 생성기를 한 option에서 차례로 돌리는 생성기다(UE UEnvQueryGenerator_Composite —
// Docs/Design/AiRuntime 11.10절). 자식은 모두 같은 item 형식을 내야 하고 다르면 template 만들기
// 오류다(AID65 — UE의 bAllowDifferentItemTypes·ForcedItemType은 들이지 않는다). 자식이 없거나
// 무효면 무효 생성기다(option이 빠진다).
//
// 사용 예:
//   // 쓰기 Borrow 안에서 registry.AddReference(access, composite, data.generators, grid).
ROCKS_CLASS()
class ROCKS_AI_API EnvQueryGeneratorComposite final : public EnvQueryGenerator {
    ROCKS_GENERATED_BODY()

public:
    explicit EnvQueryGeneratorComposite(Allocator& allocator) noexcept
        : EnvQueryGenerator(allocator), generators(allocator) {
    }

    Result<UniquePtr<EnvQueryRuntimeGenerator>>
    CreateRuntimeGenerator(EnvQueryBuildContext& context) const noexcept override;

    // 자식 생성기다(UE Generators — 차례로 돈다).
    ROCKS_PROPERTY(Edit, Category = "Generator") ObjectRefArray<EnvQueryGenerator> generators;
};

} // namespace rocks
