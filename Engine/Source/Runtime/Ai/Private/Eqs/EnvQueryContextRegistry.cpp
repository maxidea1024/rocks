#include "../AiLog.h"

#include <Ai/AiSettings.h>
#include <Ai/Eqs/Contexts/EnvQueryContextItem.generated.h>
#include <Ai/Eqs/Contexts/EnvQueryContextItem.h>
#include <Ai/Eqs/Contexts/EnvQueryContextQuerier.generated.h>
#include <Ai/Eqs/Contexts/EnvQueryContextQuerier.h>
#include <Ai/Eqs/Contexts/EnvQueryContextRegistry.h>
#include <Ai/Eqs/EnvQueryContextData.h>
#include <Ai/Eqs/EnvQueryInstance.h>
#include <Ai/Eqs/EnvQueryManager.h>
#include <Ai/Eqs/Items/EnvQueryItemTypeActor.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Controller.h>
#include <Meta/GeneratedType.h>
#include <Platform/Sync.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

// EQS context 전역 표와 내장 Querier context다(Docs/Design/AiRuntime 11.5절, AID66).
namespace rocks {

namespace {

struct ContextEntry {
    TypeId type;
    EnvQueryContextFactory factory = nullptr;
};

// 프로세스 전역 표다(모듈 등록 때 한 번 넣는다 — 고정 용량, 잠금).
struct ContextTable {
    platform::Mutex lock;
    ContextEntry entries[MaxEnvQueryContextTypes];
    usize count = 0;
};

ContextTable& Contexts() noexcept {
    static ContextTable table;
    return table;
}

// 질의 주인 context다(UE UEnvQueryContext_Querier::ProvideContext): 주인이 Actor면 그 Actor, 아니면
// null 하나. Controller 주인은 설정이 허락하지 않으면 Warning(UE).
class EnvQueryQuerierContext final : public EnvQueryRuntimeContext {
public:
    void ProvideContext(EnvQueryInstance& query, EnvQueryContextData& out) const noexcept override {
        World& world = query.GetWorld();
        const bool isActor = static_cast<bool>(world.Resolve<Actor>(query.owner));
        const bool isController = static_cast<bool>(world.Resolve<Controller>(query.owner));
        const EnvQueryManager* manager = query.Manager();
        const bool allowControllers =
            manager != nullptr && manager->Config().allowControllersAsEqsQuerier;
        if (isController && !allowControllers) {
            Log::Warning(LogEqs,
                         "Using Controller as query's owner is dangerous since Controller's "
                         "location is usually not what you expect it to be!");
        }

        if (auto set = EnvQueryItemTypeActor::SetContextHelper(out, isActor ? query.owner
                                                                            : ObjectHandle());
            !set) {
            Log::Error(LogEqs, "Query [{Query}] can't store the querier context: {Error}",
                       query.QueryName(), ErrorCodeName(set.Error()));
        }
    }
};

Result<UniquePtr<EnvQueryRuntimeContext>> MakeQuerierContext(Allocator& allocator) noexcept {
    auto made = UniquePtr<EnvQueryQuerierContext>::TryMake(allocator);
    if (!made) {
        return Result<UniquePtr<EnvQueryRuntimeContext>>::Failure(made.Error());
    }

    return Result<UniquePtr<EnvQueryRuntimeContext>>::Success(
        UniquePtr<EnvQueryRuntimeContext>(Move(made.Value())));
}

bool IsBuiltInContext(TypeId type) noexcept {
    return type == GeneratedType<EnvQueryContextQuerier>::Id() ||
           type == GeneratedType<EnvQueryContextItem>::Id();
}

} // namespace

Result<void> RegisterEnvQueryContext(TypeId type, EnvQueryContextFactory factory) noexcept {
    if (type == TypeId{} || factory == nullptr || IsBuiltInContext(type)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ContextTable& table = Contexts();
    platform::LockGuard guard(table.lock);
    for (usize index = 0; index < table.count; ++index) {
        if (table.entries[index].type == type) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    if (table.count == MaxEnvQueryContextTypes) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    table.entries[table.count] = ContextEntry{type, factory};
    ++table.count;
    return Result<void>::Success();
}

Result<void> UnregisterEnvQueryContext(TypeId type) noexcept {
    ContextTable& table = Contexts();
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

EnvQueryContextFactory FindEnvQueryContext(TypeId type) noexcept {
    if (type == GeneratedType<EnvQueryContextQuerier>::Id()) {
        return &MakeQuerierContext;
    }

    ContextTable& table = Contexts();
    platform::LockGuard guard(table.lock);
    for (usize index = 0; index < table.count; ++index) {
        if (table.entries[index].type == type) {
            return table.entries[index].factory;
        }
    }

    return nullptr;
}

} // namespace rocks
