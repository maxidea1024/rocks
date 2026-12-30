#include "../AiLog.h"

#include <Ai/AiSystem.h>
#include <Ai/DataProviders/AiDataProviderBinding.h>
#include <Ai/DataProviders/AiDataProviderQueryParams.generated.h>
#include <Ai/DataProviders/AiDataProviderQueryParams.h>
#include <Ai/DataProviders/AiDataProviderRandom.generated.h>
#include <Ai/DataProviders/AiDataProviderRandom.h>
#include <Ai/DataProviders/AiDataProviderRegistry.h>
#include <Ai/Eqs/EnvQueryInstance.h>
#include <Ai/Eqs/EnvQueryManager.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/NamePool.h>
#include <Meta/GeneratedType.h>
#include <Platform/Sync.h>
#include <World/World.h>

// data provider 전역 binder 표와 내장 binder다(Docs/Design/AiRuntime 11.3절, AID67).
namespace rocks {

namespace {

struct ProviderEntry {
    TypeId type;
    AiDataProviderBindFunction function = nullptr;
};

// 프로세스 전역 표다(모듈 등록 때 한 번 넣는다 — 고정 용량, 잠금).
struct ProviderTable {
    platform::Mutex lock;
    ProviderEntry entries[MaxAiDataProviderTypes];
    usize count = 0;
};

ProviderTable& Providers() noexcept {
    static ProviderTable table;
    return table;
}

// QueryParams 값이다(UE UAIDataProvider_QueryParams::BindData): manager의 질의 매개변수, 없으면
// 0. 질의가 있는데 이름이 없으면 그 질의에서 이름마다 한 번 Warning(UE는 조용히 0).
Result<AiDataProviderValues> BindQueryParams(AiSystem& system,
                                             const AiDataProviderBindContext& context,
                                             const void* config) noexcept {
    (void)system;
    const auto& params = *static_cast<const AiDataProviderQueryParams*>(config);
    AiDataProviderValues values;
    auto* manager = context.world->GetSubsystem<EnvQueryManager>();
    if (manager == nullptr) {
        return Result<AiDataProviderValues>::Success(values);
    }

    EnvQueryInstance* query = manager->FindQuery(context.queryId);
    if (query == nullptr) {
        return Result<AiDataProviderValues>::Success(values);
    }

    const Optional<EnvQueryParamValue> found = query->FindNamedParam(params.paramName);
    if (!found.HasValue()) {
        if (query->MarkMissingParamWarned(params.paramName)) {
            NamePool* names = query->Template().Names();
            auto lease = names != nullptr ? names->Acquire(params.paramName)
                                          : Result<NameLease>::Failure(ErrorCode::NotFound);
            Log::Warning(LogEqs, "Query [{Query}] has no parameter {Param}; using zero",
                         query->QueryName(), lease ? lease.Value().View() : StringView("unknown"));
        }

        return Result<AiDataProviderValues>::Success(values);
    }

    values.floatValue = found.Value().AsFloat();
    values.intValue = found.Value().AsInt();
    values.boolValue = found.Value().AsBool();
    return Result<AiDataProviderValues>::Success(values);
}

// Random 값이다(UE UAIDataProvider_Random::BindData): AiSystem 난수 fraction × (max − min) + min.
Result<AiDataProviderValues> BindRandom(AiSystem& system, const AiDataProviderBindContext& context,
                                        const void* config) noexcept {
    (void)context;
    const auto& random = *static_cast<const AiDataProviderRandom*>(config);
    const float fraction = system.Random().NextFloat01();
    const float value = fraction * (random.max - random.min) + random.min;
    AiDataProviderValues values;
    values.intValue = math::RoundToInt32(value);
    values.boolValue = values.intValue != 0;
    values.floatValue = random.integer ? static_cast<float>(values.intValue) : value;
    return Result<AiDataProviderValues>::Success(values);
}

AiDataProviderBindFunction BuiltInProvider(TypeId type) noexcept {
    if (type == GeneratedType<AiDataProviderQueryParams>::Id()) {
        return &BindQueryParams;
    }

    if (type == GeneratedType<AiDataProviderRandom>::Id()) {
        return &BindRandom;
    }

    return nullptr;
}

} // namespace

Result<void> RegisterAiDataProvider(TypeId type, AiDataProviderBindFunction function) noexcept {
    if (type == TypeId{} || function == nullptr || BuiltInProvider(type) != nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ProviderTable& table = Providers();
    platform::LockGuard guard(table.lock);
    for (usize index = 0; index < table.count; ++index) {
        if (table.entries[index].type == type) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    if (table.count == MaxAiDataProviderTypes) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    table.entries[table.count] = ProviderEntry{type, function};
    ++table.count;
    return Result<void>::Success();
}

Result<void> UnregisterAiDataProvider(TypeId type) noexcept {
    ProviderTable& table = Providers();
    platform::LockGuard guard(table.lock);
    for (usize index = 0; index < table.count; ++index) {
        if (table.entries[index].type == type) {
            table.entries[index] = table.entries[table.count - 1];
            --table.count;
            return Result<void>::Success();
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

AiDataProviderBindFunction FindAiDataProvider(TypeId type) noexcept {
    if (AiDataProviderBindFunction builtIn = BuiltInProvider(type)) {
        return builtIn;
    }

    ProviderTable& table = Providers();
    platform::LockGuard guard(table.lock);
    for (usize index = 0; index < table.count; ++index) {
        if (table.entries[index].type == type) {
            return table.entries[index].function;
        }
    }

    return nullptr;
}

Optional<AiDataProviderValues>
BindAiDataProvider(const AiDataProviderBindContext& context,
                   const InstancedStruct<AiDataProvider>& binding) noexcept {
    if (binding.IsEmpty()) {
        return {};
    }

    const StringView typeName =
        binding.Type().Schema().name.Size() != 0
            ? StringView(binding.Type().Schema().name.Data(), binding.Type().Schema().name.Size())
            : StringView("unknown");
    if (context.world == nullptr) {
        Log::Error(LogEqs, "Data provider {Provider} can't bind: no World", typeName);
        return {};
    }

    auto* system = context.world->GetSubsystem<AiSystem>();
    if (system == nullptr) {
        Log::Error(LogEqs, "Data provider {Provider} can't bind: the World has no AiSystem",
                   typeName);
        return {};
    }

    const AiDataProviderBindFunction function = FindAiDataProvider(binding.Type().Id());
    if (function == nullptr) {
        Log::Error(LogEqs,
                   "Data provider {Provider} can't bind: the provider type is not registered",
                   typeName);
        return {};
    }

    auto bound = function(*system, context, binding.Data());
    if (!bound) {
        Log::Error(LogEqs, "Data provider {Provider} can't bind: {Error}", typeName,
                   ErrorCodeName(bound.Error()));
        return {};
    }

    return Optional<AiDataProviderValues>(bound.Value());
}

} // namespace rocks
