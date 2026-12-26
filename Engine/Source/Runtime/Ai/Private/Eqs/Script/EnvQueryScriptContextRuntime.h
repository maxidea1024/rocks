#pragma once

#include "EnvQueryScriptInstance.h"

#include <Ai/Eqs/Contexts/EnvQueryRuntimeContext.h>
#include <Base/Guid.h>

namespace rocks {

class EnvQueryScriptContext;

// 스크립트 context의 실행 객체다(UE UEnvQueryContext_BlueprintBase::ProvideContext —
// Docs/Design/AiRuntime 14.15절). EnvQueryManager가 클래스마다 하나를 가진다.
class EnvQueryScriptContextRuntime final : public EnvQueryRuntimeContext {
public:
    // 재정의 함수의 번호다. 뒤의 것이 이긴다(UE CallMode 순서).
    enum class Function : uint8 {
        SingleActor,
        SingleLocation,
        ActorsSet,
        LocationsSet,
        Count
    };

    static constexpr usize FunctionCount = static_cast<usize>(Function::Count);

    // contextClass(EnvQueryScriptContext 파생 Sparks 클래스)의 실행 객체를 만든다. 오류: 파생
    // 클래스가 아니거나 등록되지 않음 NotFound, 객체 만들기 오류, 할당 실패.
    static Result<UniquePtr<EnvQueryRuntimeContext>> Make(World& world, Allocator& allocator,
                                                          TypeId contextClass) noexcept;

    explicit EnvQueryScriptContextRuntime(UniquePtr<EnvQueryScriptInstance> instance) noexcept;

    void ProvideContext(EnvQueryInstance& query, EnvQueryContextData& out) const noexcept override;

private:
    // 재정의한 함수 가운데 가장 뒤의 것이다(없으면 Count).
    Function Pick(EnvQueryScriptContext& script) const noexcept;

    UniquePtr<EnvQueryScriptInstance> instance_;
    Guid functionIds_[FunctionCount];
};

} // namespace rocks
