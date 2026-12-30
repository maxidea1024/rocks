#include "../../AiLog.h"
#include "EnvQueryScriptGeneratorRuntime.h"
#include "EnvQueryScriptInstance.h"

#include <Ai/Eqs/Contexts/EnvQueryContextQuerier.generated.h>
#include <Ai/Eqs/Contexts/EnvQueryContextQuerier.h>
#include <Ai/Eqs/EnvQueryBuildContext.h>
#include <Ai/Eqs/EnvQueryInstance.h>
#include <Ai/Eqs/EnvQueryManager.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorScript.h>
#include <Ai/Eqs/Items/EnvQueryItemTypeActor.h>
#include <Ai/Eqs/Items/EnvQueryItemTypePoint.h>
#include <Ai/Eqs/Script/EnvQueryScriptGenerator.generated.h>
#include <Core/Move.h>
#include <Meta/GeneratedType.h>
#include <Object/ScriptOverridable.h>
#include <Object/ScriptProxy.h>

// 스크립트 생성기 노드와 그 실행이다(Docs/Design/AiRuntime 14.15절).
namespace rocks {

namespace {

constexpr StringView DoItemGenerationName = "DoItemGeneration";

} // namespace

// --- 에셋 노드 ---

EnvQueryGeneratorScript::EnvQueryGeneratorScript(Allocator& allocator) noexcept
    : EnvQueryGenerator(allocator), context(GeneratedType<EnvQueryContextQuerier>::Id()) {
}

Result<UniquePtr<EnvQueryRuntimeGenerator>>
EnvQueryGeneratorScript::CreateRuntimeGenerator(EnvQueryBuildContext& build) const noexcept {
    using Created = Result<UniquePtr<EnvQueryRuntimeGenerator>>;
    const TypeId base = TypeIdOf<EnvQueryScriptGenerator>();
    const TypeId chosen = scriptClass.Id();
    if (chosen == TypeId{}) {
        Log::Error(LogEqs, "Query [{Query}] script generator [{Node}] has no script class",
                   build.QueryName(), build.NodeName());
        return Created::Failure(ErrorCode::InvalidArgument);
    }

    if (chosen == base) {
        Log::Error(LogEqs,
                   "Query [{Query}] script generator [{Node}] must use a Sparks class derived "
                   "from EnvQueryScriptGenerator",
                   build.QueryName(), build.NodeName());
        return Created::Failure(ErrorCode::InvalidArgument);
    }

    if (auto checked = build.CheckContextType(context, "context"); !checked) {
        return Created::Failure(checked.Error());
    }

    auto function = FindScriptOverridable(build.Types(), base, DoItemGenerationName);
    if (!function) {
        Log::Error(LogEqs,
                   "Query [{Query}] script generator [{Node}] cannot find the overridable "
                   "function {Function}",
                   build.QueryName(), build.NodeName(), DoItemGenerationName);
        return Created::Failure(function.Error());
    }

    auto values = scriptValues.TryClone(build.NodeAllocator());
    if (!values) {
        return Created::Failure(values.Error());
    }

    const EnvQueryItemType* itemType = nullptr;
    switch (generatedItemType) {
    case EnvQueryScriptItemType::Actor:
        itemType = &EnvQueryItemTypeActor::Get();
        break;
    case EnvQueryScriptItemType::Point:
        itemType = &EnvQueryItemTypePoint::Get();
        break;
    }

    return build.MakeGenerator<EnvQueryScriptGeneratorRuntime>(
        itemType, chosen, context, function.Value(), Move(values.Value()));
}

// --- 실행 ---

EnvQueryScriptGeneratorRuntime::EnvQueryScriptGeneratorRuntime(
    Allocator& allocator, const EnvQueryItemType* itemType, TypeId scriptClass, const Guid& context,
    const Guid& doItemGeneration, PropertyBag values) noexcept
    : EnvQueryRuntimeGenerator(allocator, itemType), scriptClass_(scriptClass), context_(context),
      doItemGeneration_(doItemGeneration), values_(Move(values)) {
}

void EnvQueryScriptGeneratorRuntime::GenerateItems(EnvQueryInstance& query) const noexcept {
    EnvQueryManager* manager = query.Manager();
    auto instance = manager != nullptr
                        ? manager->ScriptGenerator(query, *this)
                        : Result<EnvQueryScriptInstance*>::Failure(ErrorCode::NotReady);
    if (!instance) {
        Log::Error(LogEqs, "Query [{Query}] could not create script generator [{Node}] ({Error})",
                   query.QueryName(), NodeName(), ErrorCodeName(instance.Error()));
        return;
    }

    EnvQueryScriptCall call;
    call.query = &query;
    call.itemType = ItemType();
    call.context = context_;
    instance.Value()->Call<EnvQueryScriptGenerator>(
        call, [&](EnvQueryScriptGenerator& script) noexcept {
            if (!EnvQueryScriptOverrides(script, doItemGeneration_, DoItemGenerationName)) {
                if (script.CallState().Once(EnvQueryScriptCallState::WarnedNotImplemented)) {
                    Log::Warning(LogEqs,
                                 "EQS script {Script} does not override DoItemGeneration and "
                                 "generates no items",
                                 script.CallState().label);
                }

                return;
            }

            const auto outcome =
                GeneratedType<EnvQueryScriptGenerator>::RocksScriptCall_DoItemGeneration(script);
            if (!outcome.called) {
                WarnEnvQueryScriptCallFailed(script, DoItemGenerationName, outcome.reason);
            }
        });
}

} // namespace rocks
