#include "MaterialCookLog.h"

#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <MaterialCook/MaterialInstanceCookProcessor.h>
#include <MaterialCook/MaterialStaticVariant.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>

// MaterialInstance 쿠킹 처리기다(Docs/Design/MaterialSystem 12.8절 MS3d3 "static 변형").
namespace rocks {

namespace {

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

        parent = pointer.Value()->parent.Handle();
    }

    // 변형 판정(12.9절 MS6b 2항 — 부모 사슬 대비). 사슬 끝에 루트가 없으면 UE처럼(MI:2431–2435)
    // 변형이 아니다.
    bool variant = false;
    if (auto judged = IsMaterialStaticVariant(*context.registry, context.access, asset.Value())) {
        variant = judged.Value();
    } else if (judged.Error() == ErrorCode::NotFound) {
        Log::Warning(LogMaterialCook,
                     "Material instance {Asset} has no root material in its parent chain; it is "
                     "not cooked as a static variant",
                     context.entry != nullptr ? context.entry->id : AssetId{});
    } else {
        return InstanceFail(context, AssetDiagnosticCode::None, judged.Error());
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
