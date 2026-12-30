#pragma once

#include <Ai/Eqs/EnvQueryRuntimeGenerator.h>
#include <Base/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Meta/TypeSchema.h>
#include <Object/PropertyBag.h>

namespace rocks {

// EnvQueryGeneratorScript의 실행 생성기다(UE UEnvQueryGenerator_BlueprintBase::GenerateItems —
// Docs/Design/AiRuntime 14.15절). 불변이고, 스크립트 객체는 EnvQueryManager가 가진다.
class EnvQueryScriptGeneratorRuntime final : public EnvQueryRuntimeGenerator {
public:
    // doItemGeneration은 재정의 함수의 ID다. values는 노드별 값의 사본이다.
    EnvQueryScriptGeneratorRuntime(Allocator& allocator, const EnvQueryItemType* itemType,
                                   TypeId scriptClass, const Guid& context,
                                   const Guid& doItemGeneration, PropertyBag values) noexcept;

    TypeId ScriptClass() const noexcept {
        return scriptClass_;
    }

    const PropertyBag& ScriptValues() const noexcept {
        return values_;
    }

    void GenerateItems(EnvQueryInstance& query) const noexcept override;

private:
    TypeId scriptClass_;
    Guid context_;
    Guid doItemGeneration_;
    PropertyBag values_;
};

} // namespace rocks
