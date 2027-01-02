#include <Base/Compiler.h>

#include <AssetNugget/NuggetKey.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Error.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Plume/PlumeChannel.generated.h>
#include <Plume/PlumeChannel.h>
#include <Plume/PlumeChannelLayout.h>
#include <PlumeCook/PlumeChannelCook.h>

#include "PlumeCookLog.h"

// PlumeChannel 쿠킹 처리기다(Docs/Design/Plume/12-GameplayIntegration/12.14-Pu11b1ChannelCore.ko.md
// 12.14.10절).
namespace rocks {

namespace {

Result<void> ChannelCookFail(const CookContext& context, AssetDiagnosticCode code, ErrorCode error,
                             bool reported) noexcept {
    if (context.failure != nullptr) {
        *context.failure = AssetDiagnostic{};
        context.failure->code = error == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None : code;
        context.failure->error = error;
        context.failure->asset = context.entry != nullptr ? context.entry->id : AssetId{};
        context.failure->reported = reported;
    }

    return Result<void>::Failure(error);
}

Result<void> ChannelCookWarn(const CookContext& context, AssetDiagnosticCode code) noexcept {
    if (context.warnings == nullptr) {
        return Result<void>::Success();
    }

    CookDiagnostic warning;
    warning.warning = true;
    warning.code = code;
    warning.asset = context.entry != nullptr ? context.entry->id : AssetId{};
    return context.warnings->TryPushBack(warning);
}

} // namespace

void PlumeChannelCookProcessor::WriteSettingsKey(NuggetKeyWriter& writer,
                                                 const AssetIndexEntry& entry) const noexcept {
    (void)writer;
    (void)entry;
}

Result<void> PlumeChannelCookProcessor::Cook(CookContext& context) const noexcept {
    ObjectRegistry& registry = *context.registry;
    const ObjectAccessContext& access = context.access;
    const AssetId asset = context.entry != nullptr ? context.entry->id : AssetId{};
    auto found = registry.FindChild(access, context.package, "");
    if (!found) {
        return ChannelCookFail(context, AssetDiagnosticCode::None, found.Error(), false);
    }

    auto type = registry.AcquireType(access, found.Value());
    if (!type) {
        return ChannelCookFail(context, AssetDiagnosticCode::None, type.Error(), false);
    }

    if (type.Value().Id() != TypeIdOf<PlumeChannel>()) {
        return ChannelCookFail(context, AssetDiagnosticCode::TypeMismatch, ErrorCode::TypeMismatch,
                               false);
    }

    auto borrowed = registry.Resolve<PlumeChannel>(access, found.Value());
    if (!borrowed) {
        return ChannelCookFail(context, AssetDiagnosticCode::None, borrowed.Error(), false);
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return ChannelCookFail(context, AssetDiagnosticCode::None, value.Error(), false);
    }

    const PlumeChannel& channel = *value.Value();
    if (static_cast<uint32>(channel.handler) >
        static_cast<uint32>(PlumeChannelHandlerKind::GameplayBurst)) {
        Log::Error(LogPlumeCook, "Plume channel {Channel} has an unknown handler kind {Kind}",
                   asset, static_cast<uint32>(channel.handler));
        return ChannelCookFail(context, AssetDiagnosticCode::InvalidSetting, ErrorCode::CorruptData,
                               true);
    }

    if (static_cast<uint32>(channel.finalWritePhase) >
        static_cast<uint32>(PlumeChannelWritePhase::PreRender)) {
        Log::Error(LogPlumeCook, "Plume channel {Channel} has an unknown final write phase {Phase}",
                   asset, static_cast<uint32>(channel.finalWritePhase));
        return ChannelCookFail(context, AssetDiagnosticCode::InvalidSetting, ErrorCode::CorruptData,
                               true);
    }

    NamePool* names = registry.Names();
    if (names == nullptr) {
        return ChannelCookFail(context, AssetDiagnosticCode::None, ErrorCode::NotReady, false);
    }

    // 런타임과 같은 검사다(문구도 같다 — Make가 Error 로그를 남긴다).
    auto layout = PlumeChannelLayout::Make(*context.allocator, channel, asset, *names);
    if (!layout) {
        const bool corrupt = layout.Error() == ErrorCode::CorruptData;
        return ChannelCookFail(
            context, corrupt ? AssetDiagnosticCode::InvalidSetting : AssetDiagnosticCode::None,
            layout.Error(), corrupt);
    }

    if (channel.handler != PlumeChannelHandlerKind::Global) {
        Log::Warning(LogPlumeCook,
                     "Plume channel {Channel} uses a handler kind that is not available yet; "
                     "writes and reads fail with Unsupported at run time",
                     asset);
        if (auto warned = ChannelCookWarn(context, AssetDiagnosticCode::UnsupportedSetting);
            !warned) {
            return warned;
        }
    }

    return WriteCookedPackage(context, 0);
}

Result<void> RegisterPlumeChannelCookProcessor(void* state, CookProcessorTable& table) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return table.Register(TypeIdOf<PlumeChannel>(),
                          *static_cast<const PlumeChannelCookProcessor*>(state));
}

} // namespace rocks
