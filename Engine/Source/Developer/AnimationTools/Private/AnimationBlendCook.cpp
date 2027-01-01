#include <AnimationTools/AnimationBlendCook.h>

#include <Animation/Blend/AnimationBlend.generated.h>
#include <Animation/Blend/AnimationBlendValidation.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Object/ObjectRegistry.h>

// 애니메이션 블렌드 쿠킹 처리기다(Docs/Design/AnimationBlend 3.2절).
namespace rocks {
// 유니티 빌드에서 다른 처리기의 같은 이름 도우미와 겹치지 않게 파일 전용 namespace에 둔다.
namespace animation_blend_cook {

Result<void> CookFail(const CookContext& context, AssetDiagnosticCode code, ErrorCode error,
                      uint64 detail = 0) noexcept {
    if (context.failure != nullptr) {
        *context.failure = AssetDiagnostic{};
        context.failure->code = error == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None : code;
        context.failure->error = error;
        context.failure->asset = context.entry != nullptr ? context.entry->id : AssetId{};
        context.failure->detail = detail;
    }

    return Result<void>::Failure(error);
}

} // namespace animation_blend_cook

Result<void> AnimationBlendCookProcessor::Cook(CookContext& context) const noexcept {
    using namespace animation_blend_cook;
    ObjectRegistry& registry = *context.registry;
    const ObjectAccessContext& access = context.access;
    auto asset = registry.FindChild(access, context.package, "");
    if (!asset) {
        return CookFail(context, AssetDiagnosticCode::None, asset.Error());
    }

    auto type = registry.AcquireType(access, asset.Value());
    if (!type) {
        return CookFail(context, AssetDiagnosticCode::None, type.Error());
    }

    if (type.Value().Id() != TypeIdOf<AnimationBlend>()) {
        return CookFail(context, AssetDiagnosticCode::TypeMismatch, ErrorCode::TypeMismatch);
    }

    {
        auto borrowed = registry.Resolve<AnimationBlend>(access, asset.Value());
        if (!borrowed) {
            return CookFail(context, AssetDiagnosticCode::None, borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return CookFail(context, AssetDiagnosticCode::None, value.Error());
        }

        AnimationBlendDiagnostic failure;
        if (auto valid = ValidateAnimationBlend(registry, access, *value.Value(), &failure);
            !valid) {
            const uint64 detail = failure.index == AnimationBlendNoIndex ? 0 : failure.index;
            return CookFail(context, failure.code, valid.Error(), detail);
        }
    }

    // bulk 정렬은 프로파일 값이다(블렌드에는 bulk가 없다 — 0 = 최소 정렬 없음).
    return WriteCookedPackage(context, 0);
}

Result<void> RegisterAnimationBlendCookProcessor(void* state, CookProcessorTable& table) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return table.Register(TypeIdOf<AnimationBlend>(),
                          *static_cast<const AnimationBlendCookProcessor*>(state));
}

} // namespace rocks
