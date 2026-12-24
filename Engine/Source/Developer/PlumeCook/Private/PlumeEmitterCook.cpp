#include <Base/Compiler.h>

#include <AssetNugget/NuggetKey.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Error.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Plume/PlumeEmitter.generated.h>
#include <Plume/PlumeEmitter.h>
#include <PlumeCook/PlumeCutoutBake.h>
#include <PlumeCook/PlumeEmitterCook.h>
#include "PlumeCutoutCook.h"

// PlumeEmitter 쿠킹 처리기다(Docs/Design/Plume/10-Renderers/10.13-Pu6bCutoutBake.ko.md 10.13.4절).
namespace rocks {

namespace {

Result<void> EmitterCookFail(const CookContext& context, AssetDiagnosticCode code,
                             ErrorCode error) noexcept {
    if (context.failure != nullptr) {
        *context.failure = AssetDiagnostic{};
        context.failure->code = error == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None : code;
        context.failure->error = error;
        context.failure->asset = context.entry != nullptr ? context.entry->id : AssetId{};
    }

    return Result<void>::Failure(error);
}

} // namespace

void PlumeEmitterCookProcessor::WriteSettingsKey(NuggetKeyWriter& writer,
                                                 const AssetIndexEntry& entry) const noexcept {
    (void)entry;
    writer.WriteU32(PlumeCutoutBakeVersion);
}

Result<void> PlumeEmitterCookProcessor::Cook(CookContext& context) const noexcept {
    ObjectRegistry& registry = *context.registry;
    const ObjectAccessContext& access = context.access;
    // 1) 대표 에셋 타입이다.
    auto asset = registry.FindChild(access, context.package, "");
    if (!asset) {
        return EmitterCookFail(context, AssetDiagnosticCode::None, asset.Error());
    }

    auto type = registry.AcquireType(access, asset.Value());
    if (!type) {
        return EmitterCookFail(context, AssetDiagnosticCode::None, type.Error());
    }

    if (type.Value().Id() != TypeIdOf<PlumeEmitter>()) {
        return EmitterCookFail(context, AssetDiagnosticCode::TypeMismatch, ErrorCode::TypeMismatch);
    }

    // 2–6) 모든 버전 Sprite 렌더러 모으기·굽기(실패 진단은 공용 단계가 채운다).
    PlumeCutoutCook cutouts(*context.allocator);
    if (auto collected = cutouts.CollectEmitter(context, asset.Value()); !collected) {
        return collected;
    }

    if (auto baked = cutouts.Bake(context); !baked) {
        return baked;
    }

    // 7) 교환해 쓰고, 성공·실패 모두 다시 교환한다(되돌리기 실패는 에디터 객체에 쿠킹 값이 남은
    // 것이라 쓰기 오류보다 먼저 알린다).
    if (auto exchanged = cutouts.Exchange(context); !exchanged) {
        return exchanged;
    }

    Result<void> cooked = WriteCookedPackage(context, 0);
    if (auto restored = cutouts.Restore(context); !restored) {
        return restored;
    }

    return cooked;
}

Result<void> RegisterPlumeEmitterCookProcessor(void* state, CookProcessorTable& table) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return table.Register(TypeIdOf<PlumeEmitter>(),
                          *static_cast<const PlumeEmitterCookProcessor*>(state));
}

} // namespace rocks
