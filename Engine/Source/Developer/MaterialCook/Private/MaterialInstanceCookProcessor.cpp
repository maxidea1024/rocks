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

// 인스턴스가 static 변형인가(UE: static 값·기본 속성 override가 있으면 static permutation — 9.5절,
// MaterialInstance.cpp:2415–2424).
bool IsStaticVariant(const MaterialInstance& instance) noexcept {
    bool layered = false;
#if ROCKS_WITH_EDITOR_DATA
    layered = instance.overridesLayerStack;
#endif
    return layered || !instance.staticSwitchOverrides.IsEmpty() ||
           !instance.staticComponentMaskOverrides.IsEmpty() ||
           !instance.staticEnumOverrides.IsEmpty() || instance.traitOverrides.HasOverrides();
}

// 부모의 AssetId다(없으면 null).
AssetId ParentAsset(const CookContext& context, ObjectHandle parent) noexcept {
    if (parent.IsNull()) {
        return AssetId{};
    }

    auto outermost = context.registry->GetOutermost(context.access, parent);
    if (!outermost) {
        return AssetId{};
    }

    auto package = context.registry->Resolve<Package>(context.access, outermost.Value());
    auto pointer = package ? package.Value().Get() : Result<Package*>::Failure(package.Error());
    return pointer ? pointer.Value()->Id() : AssetId{};
}

} // namespace

Result<void> MaterialInstanceCookProcessor::Cook(CookContext& context) const noexcept {
    if (context.registry == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto asset = context.registry->FindChild(context.access, context.package, "");
    if (!asset) {
        return Result<void>::Failure(asset.Error());
    }

    bool variant = false;
    ObjectHandle parent{};
    {
        auto borrowed = context.registry->Resolve<MaterialInstance>(context.access, asset.Value());
        if (!borrowed) {
            if (context.failure != nullptr) {
                context.failure->code = AssetDiagnosticCode::TypeMismatch;
                context.failure->error = borrowed.Error();
            }

            return Result<void>::Failure(borrowed.Error());
        }

        auto pointer = borrowed.Value().Get();
        if (!pointer) {
            return Result<void>::Failure(pointer.Error());
        }

        variant = IsStaticVariant(*pointer.Value());
        parent = pointer.Value()->parent.Handle();
    }

    if (variant) {
        const AssetId self = context.entry != nullptr ? context.entry->id : AssetId{};
        const AssetId related = ParentAsset(context, parent);
        Log::Warning(LogMaterialCook,
                     "Material instance {Asset} is a static variant; it uses the parent {Parent} "
                     "artifacts until static variants are cooked",
                     self, related);
        if (context.warnings != nullptr) {
            if (auto pushed = context.warnings->TryPushBack(
                    CookDiagnostic{AssetDiagnosticCode::MaterialStaticVariantPending, true, self,
                                   related, 0, ErrorCode::None});
                !pushed) {
                return pushed;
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
