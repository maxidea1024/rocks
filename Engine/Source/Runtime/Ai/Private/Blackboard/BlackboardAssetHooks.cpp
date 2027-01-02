#include <Ai/Blackboard/BlackboardAssetHooks.h>
#include <Ai/Blackboard/BlackboardData.generated.h>
#include <Ai/Blackboard/BlackboardData.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

namespace {

// 새 blackboard에만 자기 Actor key를 맞춘다. 고치기와 열기는 저장된 key를 그대로 둔다.
Result<void> FillNewBlackboard(const AssetTypeHookContext& context,
                               Span<const StringView> assignedFields,
                               AssetSourceRebuildSink& sink) noexcept {
    if (auto base = context.CallBaseRebuildSource(assignedFields, sink); !base) {
        return base;
    }

    if (sink.Cause() != AssetSourceRebuildCause::New) {
        return Result<void>::Success();
    }

    NamePool* const names = context.registry.Names();
    auto selfKey = names != nullptr ? names->TryIntern(BlackboardData::SelfKeyName)
                                    : Result<Name>::Failure(ErrorCode::NotReady);
    if (!selfKey) {
        return Result<void>::Failure(selfKey.Error());
    }

    if (auto allowed = sink.BeforeWrite(); !allowed) {
        return allowed;
    }

    auto borrowed =
        context.registry.ResolveForWrite<BlackboardData>(context.access, context.object);
    auto data =
        borrowed ? borrowed.Value().Get() : Result<BlackboardData*>::Failure(borrowed.Error());
    if (!data) {
        return Result<void>::Failure(data.Error());
    }

    return data.Value()->UpdateSelfKey(selfKey.Value());
}

} // namespace

Result<void> RegisterBlackboardAssetHooks(AssetTypeHookTable& table,
                                          Array<AssetTypeHookRegistration>& out) noexcept {
    AssetTypeHooks hooks;
    hooks.rebuildSource = &FillNewBlackboard;
    auto registered = table.Register(GeneratedType<BlackboardData>::Id(), hooks);
    return registered ? out.TryPushBack(Move(registered.Value()))
                      : Result<void>::Failure(registered.Error());
}

} // namespace rocks
