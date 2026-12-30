#include <MaterialCook/MaterialFunctionChain.h>

#include <Base/Compiler.h>
#include <Material/MaterialFunctionInstance.generated.h>
#include <Material/MaterialFunctionInstance.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

Result<void> ReadMaterialFunctionChain(const MaterialCookGatherContext& context,
                                       ObjectHandle function, MaterialFunctionChain& out) noexcept {
    out = MaterialFunctionChain{};
#if ROCKS_WITH_EDITOR_DATA
    ObjectRegistry& registry = *context.registry;
    ObjectHandle current = function;
    while (!current.IsNull()) {
        auto type = registry.AcquireType(context.access, current);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        if (!type.Value().IsA(TypeIdOf<MaterialFunctionInstance>())) {
            out.function = current;
            return Result<void>::Success();
        }

        if (out.count == MaterialFunctionChain::MaxInstances) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        out.instances[out.count++] = current;
        auto instance = registry.Resolve<MaterialFunctionInstance>(context.access, current);
        auto pointer = instance ? instance.Value().Get()
                                : Result<MaterialFunctionInstance*>::Failure(instance.Error());
        if (!pointer) {
            return Result<void>::Failure(pointer.Error());
        }

        auto parent = FollowMaterialAsset(context.opener, pointer.Value()->parent.Handle());
        if (!parent) {
            return Result<void>::Failure(parent.Error());
        }

        current = parent.Value();
    }
#else
    // 함수 인스턴스의 내용은 에디터 데이터다.
    (void)context;
    (void)function;
#endif

    return Result<void>::Success();
}

} // namespace rocks
