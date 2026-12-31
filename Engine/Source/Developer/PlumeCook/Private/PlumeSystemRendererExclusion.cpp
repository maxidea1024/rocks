#include <Base/Compiler.h>

#include "PlumeSystemRendererExclusion.h"

#include "PlumeCookLog.h"
#include "PlumeReadRendererStaticState.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetRuntime/OutermostPackage.h>
#include <AssetRuntime/PackageHardDependencies.h>
#include <Core/Text/NamePool.h>
#include <Object/ObjectRegistry.h>
#include <Plume/PlumeEmitterVersion.generated.h>
#include <Plume/PlumeEmitterVersion.h>
#include <Plume/PlumeRendererProperties.generated.h>
#include <Plume/PlumeRendererProperties.h>
#include <Plume/PlumeSystemRenderers.h>
#include <PlumeSchema/PlumeCookOutTags.h>
#include <TargetProfiles/TargetProfile.h>

// 시스템 쿠킹의 렌더러 제외다(Docs/Design/Plume/10-Renderers/10.19-Pu6dMaterialContract.ko.md
// 10.19.4절).
namespace rocks {

namespace {

#if ROCKS_WITH_EDITOR_DATA

constexpr StringView ExclusionRefreshHint =
    "re-save the asset with refreshed static values: plume-refresh-static-values --apply";

AssetId ExclusionAsset(const CookContext& context) noexcept {
    return context.entry != nullptr ? context.entry->id : AssetId{};
}

Result<void> ExclusionFail(const CookContext& context, AssetDiagnosticCode code, ErrorCode error,
                           uint64 detail = 0, AssetId related = AssetId{}) noexcept {
    if (context.failure != nullptr) {
        *context.failure = AssetDiagnostic{};
        context.failure->code = error == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None : code;
        context.failure->error = error;
        context.failure->asset = ExclusionAsset(context);
        context.failure->related = related;
        context.failure->detail = detail;
    }

    return Result<void>::Failure(error);
}

Result<void> ExclusionWarn(const CookContext& context, AssetDiagnosticCode code,
                           uint32 setting) noexcept {
    if (context.warnings == nullptr) {
        return Result<void>::Success();
    }

    CookDiagnostic warning;
    warning.warning = true;
    warning.code = code;
    warning.asset = ExclusionAsset(context);
    warning.setting = setting;
    return context.warnings->TryPushBack(warning);
}

// 쿠킹 대상의 색인 항목에 렌더러 제외 표지가 있는가(옛 에셋은 없다).
bool HasCookOutMarker(const CookContext& context) noexcept {
    if (context.entry == nullptr) {
        return false;
    }

    for (const PackageTag& tag : context.entry->tags) {
        if (tag.key.View() == PlumeCookOutVersionTagKey &&
            tag.value.View() == PlumeCookOutVersionValue) {
            return true;
        }
    }

    return false;
}

StringView StaticText(const Optional<bool>& value, StringView missing) noexcept {
    if (!value.HasValue()) {
        return missing;
    }

    return value.Value() ? StringView("true") : StringView("false");
}

#endif

} // namespace

PlumeSystemRendererExclusion::~PlumeSystemRendererExclusion() noexcept {
    (void)RestoreRemoved();
}

Result<void> PlumeSystemRendererExclusion::Plan(const CookContext& context, ObjectHandle system,
                                                const PlumeCompiledSystemData& compiled) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    ObjectRegistry& registry = *context.registry;
    const ObjectAccessContext& access = context.access;
    if (registry.Names() == nullptr || context.profile == nullptr) {
        return ExclusionFail(context, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    const bool marker = HasCookOutMarker(context);
    const bool setting = context.profile->plumeCookOutStaticDisabledRenderers;
    excluded_.Clear();
    entries_.Clear();

    // slot 이름(이미터 이름공간 풀이)·쿠킹 범위 렌더러·판정 입력이다.
    Array<Name> slotNames(*allocator_);
    Array<PlumeSystemRendererEntry> renderers(*allocator_);
    Array<PlumeRendererStaticState> states(*allocator_);
    if (auto read = PlumeReadSystemRendererStaticStates(registry, access, system, compiled,
                                                        slotNames, renderers, states);
        !read) {
        return ExclusionFail(context, AssetDiagnosticCode::None, read.Error());
    }

    const AssetId asset = ExclusionAsset(context);
    for (usize at = 0; at < renderers.Size(); ++at) {
        const PlumeSystemRendererEntry& entry = renderers[at];
        const PlumeRendererStaticState& renderer = states[at];
        auto lease = registry.Names()->Acquire(slotNames[entry.slot]);
        if (!lease) {
            return ExclusionFail(context, AssetDiagnosticCode::None, lease.Error());
        }

        const StringView emitterName = lease.Value().View();
        if (renderer.sharedConflict) {
            Log::Warning(
                LogPlumeCook,
                "Plume system cook of {Asset}: renderer {Renderer} of emitter {Emitter} is "
                "shared by slots whose static enabled values differ; its static value is "
                "treated as unresolved and the renderer is not excluded by it",
                asset, entry.renderer, emitterName);
        }

        const bool compiledFalse = renderer.compiled.HasValue() && !renderer.compiled.Value();
        // 저장 칸과 컴파일 값을 견준다(10.19.4.4절). 칸이 렌더러를 빼는 쪽으로 낡았으면(그 칸이
        // 실제로 빼기를 정하는 쿠킹에서) 오류, 남기는 쪽으로 낡았으면 경고다.
        const bool savedFalse =
            renderer.bound && renderer.saved.HasValue() && !renderer.saved.Value();
        const bool drives = marker && setting && renderer.enabled;
        if (savedFalse && !compiledFalse) {
            if (drives) {
                Log::Error(LogPlumeCook,
                           "Plume system cook of {Asset}: renderer {Renderer} of emitter {Emitter} "
                           "has a stale static enabled value (saved false, compiled {Compiled}); "
                           "{Hint}",
                           asset, entry.renderer, emitterName,
                           StaticText(renderer.compiled, "unresolved"), ExclusionRefreshHint);
                return ExclusionFail(context, AssetDiagnosticCode::PlumeRendererStaticValueStale,
                                     ErrorCode::InvalidArgument,
                                     (static_cast<uint64>(entry.slot) << 32) | entry.renderer);
            }
        }

        const bool outdated = compiledFalse && !savedFalse;
        const bool staleUnused = savedFalse && !compiledFalse && !drives;
        if (outdated || staleUnused) {
            Log::Warning(LogPlumeCook,
                         "Plume system cook of {Asset}: renderer {Renderer} of emitter {Emitter} "
                         "has an outdated static enabled value (saved {Saved}, compiled "
                         "{Compiled}); {Hint}",
                         asset, entry.renderer, emitterName, StaticText(renderer.saved, "empty"),
                         StaticText(renderer.compiled, "unresolved"), ExclusionRefreshHint);
            const uint32 setting16 = ((entry.slot & 0xFFFFu) << 16) | (entry.renderer & 0xFFFFu);
            if (auto warned = ExclusionWarn(
                    context, AssetDiagnosticCode::PlumeRendererStaticValueOutdated, setting16);
                !warned) {
                return ExclusionFail(context, AssetDiagnosticCode::None, warned.Error());
            }
        }

        // 뺄 렌더러를 정한다(표지가 있는 에셋만 — 태그와 같은 저장 칸으로).
        if (!marker) {
            continue;
        }

        const bool disabled = !renderer.enabled;
        const bool staticDisabled = setting && renderer.enabled && savedFalse;
        if (!disabled && !staticDisabled) {
            continue;
        }

        // 쓰기에 줄 객체는 한 번이다. 목록 칸은 판·번호마다 한 번 뺀다(한 목록에 두 번 있는 객체는
        // 두 칸 모두 빼고, 두 slot이 같은 사본을 가리켜 같은 칸이 두 번 나오면 한 번만 뺀다).
        bool seenObject = false;
        for (const ObjectHandle known : excluded_) {
            seenObject = seenObject || known == entry.handle;
        }

        if (!seenObject) {
            if (auto pushed = excluded_.TryPushBack(entry.handle); !pushed) {
                return ExclusionFail(context, AssetDiagnosticCode::None, pushed.Error());
            }
        }

        bool seenSlot = false;
        for (const PlumeSystemRendererEntry& known : entries_) {
            seenSlot =
                seenSlot || (known.version == entry.version && known.renderer == entry.renderer);
        }

        if (seenSlot) {
            continue;
        }

        if (auto pushed = entries_.TryPushBack(entry); !pushed) {
            return ExclusionFail(context, AssetDiagnosticCode::None, pushed.Error());
        }

        Log::Info(LogPlumeCook,
                  "Plume system cook of {Asset}: renderer {Renderer} of emitter {Emitter} is not "
                  "cooked ({Reason})",
                  asset, entry.renderer, emitterName,
                  disabled ? StringView("disabled")
                           : StringView("static enabled binding is false"));
    }

    return Result<void>::Success();
#else
    (void)system;
    (void)compiled;
    return ExclusionFail(context, AssetDiagnosticCode::None, ErrorCode::Unsupported);
#endif
}

Result<void>
PlumeSystemRendererExclusion::CheckTags(const CookContext& context,
                                        Span<const ObjectHandle> loadDependencies) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    if (!HasCookOutMarker(context) || context.profile == nullptr) {
        return Result<void>::Success();
    }

    const StringView key = context.profile->plumeCookOutStaticDisabledRenderers
                               ? PlumeCookOutStaticTagKey
                               : PlumeCookOutDisabledTagKey;
    bool any = false;
    for (const PackageTag& tag : context.entry->tags) {
        any = any || tag.key.View() == key;
    }

    if (!any) {
        return Result<void>::Success();
    }

    Array<AssetId> kept(*allocator_);
    if (auto collected = CollectPackageHardDependencies(
            *allocator_, *context.registry, context.access, context.package, PackageKind::Cooked,
            excluded_.View(), kept);
        !collected) {
        return ExclusionFail(context, AssetDiagnosticCode::None, collected.Error());
    }

    // 쿠킹이 Soft 참조를 Hard로 올린 에셋이다(포트 로드 의존 — 저장 태그가 알 수 없다).
    Array<AssetId> promoted(*allocator_);
    for (const ObjectHandle load : loadDependencies) {
        auto id = OutermostPackageId(*context.registry, context.access, load);
        if (!id) {
            return ExclusionFail(context, AssetDiagnosticCode::None, id.Error());
        }

        if (auto pushed = promoted.TryPushBack(id.Value()); !pushed) {
            return ExclusionFail(context, AssetDiagnosticCode::None, pushed.Error());
        }
    }

    for (const PackageDependencyEntry& dependency : context.entry->dependencies) {
        if (dependency.kind == PackageDependencyKind::Soft) {
            if (auto pushed = promoted.TryPushBack(dependency.asset); !pushed) {
                return ExclusionFail(context, AssetDiagnosticCode::None, pushed.Error());
            }
        }
    }

    for (const PackageTag& tag : context.entry->tags) {
        if (tag.key.View() != key) {
            continue;
        }

        auto id = AssetId::TryParse(tag.value.View());
        if (!id) {
            return ExclusionFail(context, AssetDiagnosticCode::PlumeCookOutTagStale,
                                 ErrorCode::CorruptData);
        }

        bool soft = false;
        for (const AssetId known : promoted) {
            soft = soft || known == id.Value();
        }

        for (const AssetId remaining : kept) {
            if (soft || !(remaining == id.Value())) {
                continue;
            }

            Log::Error(LogPlumeCook,
                       "Plume system cook of {Asset}: saved tags say {Dependency} is not cooked, "
                       "but a cooked object still references it (unsaved edits or stale tags); "
                       "re-save the asset",
                       ExclusionAsset(context), id.Value());
            return ExclusionFail(context, AssetDiagnosticCode::PlumeCookOutTagStale,
                                 ErrorCode::InvalidArgument, 0, id.Value());
        }
    }

    return Result<void>::Success();
#else
    return ExclusionFail(context, AssetDiagnosticCode::None, ErrorCode::Unsupported);
#endif
}

Result<void> PlumeSystemRendererExclusion::Remove(const CookContext& context) noexcept {
    registry_ = context.registry;
    access_ = context.access;
    // 같은 판 안에서 뒤 번호부터 빼서 앞 번호가 그대로 맞게 한다.
    while (removed_ < entries_.Size()) {
        const PlumeSystemRendererEntry& entry = entries_[entries_.Size() - 1 - removed_];
        auto borrowed = registry_->Resolve<PlumeEmitterVersion>(access_, entry.version);
        auto version = borrowed ? borrowed.Value().Get()
                                : Result<PlumeEmitterVersion*>::Failure(borrowed.Error());
        if (!version) {
            return ExclusionFail(context, AssetDiagnosticCode::None, version.Error());
        }

        PlumeEmitterVersion& value = *version.Value();
        if (entry.renderer >= value.renderers.Size() ||
            !(value.renderers[entry.renderer] == entry.handle)) {
            return ExclusionFail(context, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
        }

        if (auto removed = registry_->RemoveReferenceAt(access_, entry.version, value.renderers,
                                                        entry.renderer);
            !removed) {
            return ExclusionFail(context, AssetDiagnosticCode::None, removed.Error());
        }

        ++removed_;
    }

    return Result<void>::Success();
}

Result<void> PlumeSystemRendererExclusion::Restore(const CookContext& context) noexcept {
    if (auto restored = RestoreRemoved(); !restored) {
        return ExclusionFail(context, AssetDiagnosticCode::None, restored.Error());
    }

    return Result<void>::Success();
}

Result<void> PlumeSystemRendererExclusion::RestoreRemoved() noexcept {
    // 뺀 칸 가운데 앞 번호부터 되돌린다(entries_[size - removed_]가 가장 앞이다).
    while (removed_ > 0) {
        const PlumeSystemRendererEntry& entry = entries_[entries_.Size() - removed_];
        auto borrowed = registry_->Resolve<PlumeEmitterVersion>(access_, entry.version);
        auto version = borrowed ? borrowed.Value().Get()
                                : Result<PlumeEmitterVersion*>::Failure(borrowed.Error());
        if (!version) {
            return Result<void>::Failure(version.Error());
        }

        if (auto inserted = registry_->InsertReferenceAt(
                access_, entry.version, version.Value()->renderers, entry.renderer, entry.handle);
            !inserted) {
            return inserted;
        }

        --removed_;
    }

    return Result<void>::Success();
}

} // namespace rocks
