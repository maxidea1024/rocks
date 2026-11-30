#include "MaterialCookLog.h"

#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <MaterialCook/MaterialInstanceCookProcessor.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>

// MaterialInstance 쿠킹 처리기다(Docs/Design/MaterialSystem 12.8절 MS3d3 "static 변형").
namespace rocks {

namespace {

// 인스턴스가 static 변형인가(UE InitStaticPermutation — MaterialInstance.cpp:2422 `Parent &&
// (HasStaticParameters() || HasOverridenBaseProperties())`, 9.5절·12.8절 MS3d3). 부모 값 대조와
// 엔진 기본 머티리얼 부모 제외는 MS6이다(그 전에는 덮은 값이 있으면 센다).
bool IsStaticVariant(const MaterialInstance& instance) noexcept {
    if (instance.parent.Handle().IsNull()) {
        return false;
    }

    bool layered = false;
#if ROCKS_WITH_EDITOR_DATA
    layered = instance.overridesLayerStack;
#endif
    return layered || !instance.staticSwitchOverrides.IsEmpty() ||
           !instance.staticComponentMaskOverrides.IsEmpty() ||
           !instance.staticEnumOverrides.IsEmpty() ||
           instance.traitOverrides.HasStaticPermutationOverrides();
}

// 처리기 실패다(TypeMismatch가 아니면 code None — 원인은 error).
Result<void> InstanceFail(const CookContext& context, AssetDiagnosticCode code,
                          ErrorCode error) noexcept {
    if (context.failure != nullptr) {
        *context.failure = AssetDiagnostic{};
        context.failure->code = code;
        context.failure->error = error;
        context.failure->asset = context.entry != nullptr ? context.entry->id : AssetId{};
    }

    return Result<void>::Failure(error);
}

// 부모의 AssetId다(찾지 못하면 Warning Log와 null).
AssetId ParentAsset(const CookContext& context, AssetId self, ObjectHandle parent) noexcept {
    auto outermost = context.registry->GetOutermost(context.access, parent);
    if (outermost) {
        auto package = context.registry->Resolve<Package>(context.access, outermost.Value());
        auto pointer = package ? package.Value().Get() : Result<Package*>::Failure(package.Error());
        if (pointer) {
            return pointer.Value()->Id();
        }
    }

    Log::Warning(LogMaterialCook,
                 "Material instance {Asset}: the parent asset id cannot be found; the static "
                 "variant warning has no related asset",
                 self);
    return AssetId{};
}

} // namespace

Result<void> MaterialInstanceCookProcessor::Cook(CookContext& context) const noexcept {
    if (context.registry == nullptr) {
        return InstanceFail(context, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    auto asset = context.registry->FindChild(context.access, context.package, "");
    if (!asset) {
        return InstanceFail(context, AssetDiagnosticCode::None, asset.Error());
    }

    // Material 처리기처럼 형식으로 TypeMismatch를 가린다(Resolve 실패를 형식 불일치로 보지 않는다).
    auto type = context.registry->AcquireType(context.access, asset.Value());
    if (!type) {
        return InstanceFail(context, AssetDiagnosticCode::None, type.Error());
    }

    if (!type.Value().IsA(TypeIdOf<MaterialInstance>())) {
        return InstanceFail(context, AssetDiagnosticCode::TypeMismatch, ErrorCode::TypeMismatch);
    }

    bool variant = false;
    ObjectHandle parent{};
    {
        auto borrowed = context.registry->Resolve<MaterialInstance>(context.access, asset.Value());
        if (!borrowed) {
            return InstanceFail(context, AssetDiagnosticCode::None, borrowed.Error());
        }

        auto pointer = borrowed.Value().Get();
        if (!pointer) {
            return InstanceFail(context, AssetDiagnosticCode::None, pointer.Error());
        }

        variant = IsStaticVariant(*pointer.Value());
        parent = pointer.Value()->parent.Handle();
    }

    if (variant) {
        const AssetId self = context.entry != nullptr ? context.entry->id : AssetId{};
        const AssetId related = ParentAsset(context, self, parent);
        Log::Warning(LogMaterialCook,
                     "Material instance {Asset} is a static variant; it uses the parent {Parent} "
                     "artifacts until static variants are cooked",
                     self, related);
        if (context.warnings != nullptr) {
            if (auto pushed = context.warnings->TryPushBack(
                    CookDiagnostic{AssetDiagnosticCode::MaterialStaticVariantPending, true, self,
                                   related, 0, ErrorCode::None});
                !pushed) {
                return InstanceFail(context, AssetDiagnosticCode::None, pushed.Error());
            }
        }
    }

    return WriteCookedPackage(context, 0);
}

Result<void> RegisterMaterialInstanceCookProcessor(void* state,
                                                   CookProcessorTable& table) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return table.Register(TypeIdOf<MaterialInstance>(),
                          *static_cast<const MaterialInstanceCookProcessor*>(state));
}

} // namespace rocks
