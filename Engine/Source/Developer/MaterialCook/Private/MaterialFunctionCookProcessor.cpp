#include <Material/MaterialFunctionBase.generated.h>
#include <Material/MaterialFunctionBase.h>
#include <MaterialCook/MaterialFunctionCookProcessor.h>

// 머티리얼 함수의 의존 판정 처리기다(Docs/Design/MaterialSystem 12.8절 개정 184).
namespace rocks {

Result<void> MaterialFunctionCookProcessor::Cook(CookContext& context) const noexcept {
    (void)context;
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> RegisterMaterialFunctionCookProcessor(void* state,
                                                   CookProcessorTable& table) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return table.Register(TypeIdOf<MaterialFunctionBase>(),
                          *static_cast<const MaterialFunctionCookProcessor*>(state));
}

} // namespace rocks
