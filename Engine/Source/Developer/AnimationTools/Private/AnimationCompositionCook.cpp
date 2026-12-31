#include "EventSettingsIssueLog.h"

#include <AnimationTools/AnimationCompositionCook.h>

#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationCompositionValidation.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Object/ObjectRegistry.h>

// 애니메이션 컴포지션 쿠킹 처리기다(Docs/Design/AnimationComposition 4.3절 — ACM1).
namespace rocks {
// 유니티 빌드에서 다른 처리기의 같은 이름 도우미와 겹치지 않게 파일 전용 namespace에 둔다.
namespace animation_composition_cook {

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

} // namespace animation_composition_cook

Result<void> AnimationCompositionCookProcessor::Cook(CookContext& context) const noexcept {
    using namespace animation_composition_cook;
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

    if (type.Value().Id() != TypeIdOf<AnimationComposition>()) {
        return CookFail(context, AssetDiagnosticCode::TypeMismatch, ErrorCode::TypeMismatch);
    }

    {
        auto borrowed = registry.Resolve<AnimationComposition>(access, asset.Value());
        if (!borrowed) {
            return CookFail(context, AssetDiagnosticCode::None, borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return CookFail(context, AssetDiagnosticCode::None, value.Error());
        }

        AnimationCompositionDiagnostic failure;
        if (auto valid = ValidateAnimationComposition(registry, access, *value.Value(), &failure);
            !valid) {
            const uint64 detail = failure.index == AnimationCompositionNoIndex ? 0 : failure.index;
            animation_tools_detail::LogEventSettingsIssue(
                context.entry != nullptr ? context.entry->id : AssetId{}, failure.index,
                failure.settingsIssue);
            return CookFail(context, failure.code, valid.Error(), detail);
        }
    }

    // bulk 정렬은 프로파일 값이다(컴포지션에는 bulk가 없다 — 0 = 최소 정렬 없음).
    return WriteCookedPackage(context, 0);
}

Result<void> RegisterAnimationCompositionCookProcessor(void* state,
                                                       CookProcessorTable& table) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return table.Register(TypeIdOf<AnimationComposition>(),
                          *static_cast<const AnimationCompositionCookProcessor*>(state));
}

} // namespace rocks
