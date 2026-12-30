#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <MaterialCook/MaterialInstanceCookProcessor.h>

// MaterialInstance 쿠킹 처리기 등록이다(Docs/Design/MaterialSystem 12.9절 MS6b 8항 — 쿠킹은
// MaterialCookProcessor::CookInstance).
namespace rocks {

Result<void> RegisterMaterialInstanceCookProcessor(void* state,
                                                   CookProcessorTable& table) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return table.Register(TypeIdOf<MaterialInstance>(),
                          *static_cast<const MaterialInstanceCookProcessor*>(state));
}

} // namespace rocks
