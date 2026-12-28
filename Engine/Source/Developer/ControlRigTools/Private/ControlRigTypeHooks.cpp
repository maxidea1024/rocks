#include <ControlRigTools/ControlRigTypeHooks.h>

#include <ControlRig/ControlRig.generated.h>
#include <ControlRig/ControlRig.h>
#include <ControlRigTools/ControlRigFunctionReferences.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>

namespace rocks {
namespace control_rig_type_hooks {

#if ROCKS_WITH_EDITOR_DATA

Result<void> CollectBuildDependencies(const AssetTypeHookContext& context,
                                      AssetDependencySink& sink) noexcept {
    if (auto base = context.CallBaseBuildDependencies(sink); !base) {
        return base;
    }

    NamePool* const names = context.registry.Names();
    if (names == nullptr) {
        return Result<void>::Success();
    }

    auto borrowed = context.registry.Resolve<ControlRig>(context.access, context.object);
    auto value = borrowed ? borrowed.Value().Get() : Result<ControlRig*>::Failure(borrowed.Error());
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    // 그 함수가 부르는 rig는 그 에셋의 의존이다. 쿠킹의 키가 의존을 끝까지 이어 계산한다.
    SystemAllocator allocator;
    Array<Guid> rigs(allocator);
    if (auto collected = CollectControlRigFunctionRigs(value.Value()->document, context.asset.value,
                                                       *names, rigs);
        !collected) {
        return collected;
    }

    for (const Guid rig : rigs) {
        if (auto added = sink.Add(AssetId{rig}); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace control_rig_type_hooks

Result<void> RegisterControlRigTypeHooks(void* state, AssetTypeHookTable& table,
                                         Array<AssetTypeHookRegistration>& tokens) noexcept {
    (void)state;
    AssetTypeHooks hooks;
#if ROCKS_WITH_EDITOR_DATA
    hooks.buildDependencies = &control_rig_type_hooks::CollectBuildDependencies;
#endif
    if (auto reserved = tokens.TryReserve(tokens.Size() + 1); !reserved) {
        return reserved;
    }

    auto token = table.Register(TypeIdOf<ControlRig>(), hooks);
    if (!token) {
        return Result<void>::Failure(token.Error());
    }

    return tokens.TryPushBack(Move(token.Value()));
}

} // namespace rocks
