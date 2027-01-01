#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Fatal.h>
#include <Plume/PlumeEmitter.generated.h>
#include <Plume/PlumeEmitter.h>
#include <Plume/PlumeEmitterVersion.generated.h>
#include <Plume/PlumeEmitterVersion.h>
#include <Plume/PlumeMeshRendererProperties.generated.h>
#include <Plume/PlumeMeshRendererProperties.h>
#include <Plume/PlumeRendererProperties.generated.h>
#include <Plume/PlumeRendererProperties.h>
#include <PlumeTools/PlumeMeshLodCache.h>
#include <PlumeTools/PlumeMeshLodUnresolved.h>
#include "PlumeCookLog.h"
#include "PlumeMeshLodCook.h"

// 패키지 Mesh LOD 값 쿠킹이다(Docs/Design/Plume/10-Renderers/10.17-Pu7dMeshPrep.ko.md 10.17.2절).
namespace rocks {

namespace {

Result<void> MeshLodCookFail(const CookContext& context, ErrorCode error) noexcept {
    if (context.failure != nullptr) {
        *context.failure = AssetDiagnostic{};
        context.failure->code = AssetDiagnosticCode::None;
        context.failure->error = error;
        context.failure->asset = context.entry != nullptr ? context.entry->id : AssetId{};
    }

    return Result<void>::Failure(error);
}

#if ROCKS_WITH_EDITOR_DATA

// 원소 하나가 held에 차지하는 칸 수다(lodLevel·lodBias).
constexpr usize MeshLodHeldPerMesh = 2;

// 풀리지 않은 binding 하나를 쿠킹 진단 경고와 Warning 로그로 알린다(10.17.2절 — 함수는 로그를
// 쓰지 않고 부르는 쪽이 보고한다).
Result<void> MeshLodCookWarn(const CookContext& context,
                             const PlumeMeshLodUnresolved& unresolved) noexcept {
    const AssetId asset = context.entry != nullptr ? context.entry->id : AssetId{};
    Log::Warning(LogPlumeCook,
                 "Plume cook of {Asset}: Mesh LOD binding {Name} of mesh {Index} does not name a "
                 "static int variable written by the system; the default {Value} is used",
                 asset, unresolved.resolvedName.View(), unresolved.meshIndex,
                 unresolved.defaultValue);
    if (context.warnings == nullptr) {
        return Result<void>::Success();
    }

    CookDiagnostic warning;
    warning.warning = true;
    warning.code = AssetDiagnosticCode::PlumeMeshLodBindingUnresolved;
    warning.asset = asset;
    warning.setting = static_cast<uint32>(unresolved.meshIndex);
    return context.warnings->TryPushBack(warning);
}

// held의 편집 값을 렌더러에 돌려준다. 원소 수는 교환과 되돌리기 사이에 바뀌지 않는다(쓰기는
// 값을 읽기만 한다) — 다르면 계약 위반이다.
void MeshLodCookPut(PlumeMeshRendererProperties& renderer, const Array<int32>& held) noexcept {
    if (held.Size() != renderer.meshes.Size() * MeshLodHeldPerMesh) {
        platform::Fatal("Plume mesh LOD cook restore found a different mesh count");
    }

    for (usize index = 0; index < renderer.meshes.Size(); ++index) {
        renderer.meshes[index].lodLevel = held[index * MeshLodHeldPerMesh];
        renderer.meshes[index].lodBias = held[index * MeshLodHeldPerMesh + 1];
    }
}

#endif

} // namespace

PlumeMeshLodCook::PlumeMeshLodCook(Allocator& allocator) noexcept
    : allocator_(&allocator), jobs_(allocator) {
}

bool PlumeMeshLodCook::Has(ObjectHandle renderer) const noexcept {
    for (const PlumeMeshLodCookJob& job : jobs_) {
        if (job.renderer == renderer) {
            return true;
        }
    }

    return false;
}

Result<void> PlumeMeshLodCook::CollectEmitter(const CookContext& context,
                                              ObjectHandle emitterHandle, StringView emitterName,
                                              Guid activeVersion,
                                              const PlumeCompiledSystemData* compiled) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    ObjectRegistry& registry = *context.registry;
    const ObjectAccessContext& access = context.access;
    auto borrowed = registry.Resolve<PlumeEmitter>(access, emitterHandle);
    if (!borrowed) {
        return MeshLodCookFail(context, borrowed.Error());
    }

    auto emitter = borrowed.Value().Get();
    if (!emitter) {
        return MeshLodCookFail(context, emitter.Error());
    }

    const ObjectRefArray<PlumeEmitterVersion>& versions = emitter.Value()->versions;
    for (usize versionIndex = 0; versionIndex < versions.Size(); ++versionIndex) {
        auto versionBorrow = registry.Resolve<PlumeEmitterVersion>(access, versions[versionIndex]);
        auto version = versionBorrow ? versionBorrow.Value().Get()
                                     : Result<PlumeEmitterVersion*>::Failure(versionBorrow.Error());
        if (!version) {
            return MeshLodCookFail(context, version.Error());
        }

        // 실행에 쓰는 판만 시스템 기록을 쓴다 — 나머지 판은 binding 기본값이다.
        const bool active = activeVersion != Guid{} && version.Value()->version.id == activeVersion;
        const ObjectRefArray<PlumeRendererProperties>& renderers = version.Value()->renderers;
        for (usize rendererIndex = 0; rendererIndex < renderers.Size(); ++rendererIndex) {
            const ObjectHandle rendererHandle = renderers[rendererIndex];
            if (rendererHandle.IsNull() || Has(rendererHandle)) {
                continue;
            }

            auto rendererBorrow = registry.Resolve<PlumeRendererProperties>(access, rendererHandle);
            auto renderer = rendererBorrow
                                ? rendererBorrow.Value().Get()
                                : Result<PlumeRendererProperties*>::Failure(rendererBorrow.Error());
            if (!renderer) {
                return MeshLodCookFail(context, renderer.Error());
            }

            if (renderer.Value()->AsMesh() == nullptr) {
                continue;
            }

            PlumeMeshLodCookJob job(*allocator_);
            job.renderer = rendererHandle;
            job.compiled = active ? compiled : nullptr;
            if (auto named = job.emitterName.TryAppend(emitterName); !named) {
                return MeshLodCookFail(context, named.Error());
            }

            if (auto pushed = jobs_.TryPushBack(Move(job)); !pushed) {
                return MeshLodCookFail(context, pushed.Error());
            }
        }
    }

    return Result<void>::Success();
#else
    (void)emitterHandle;
    (void)emitterName;
    (void)activeVersion;
    (void)compiled;
    return MeshLodCookFail(context, ErrorCode::Unsupported);
#endif
}

Result<void> PlumeMeshLodCook::ExchangeJob(const CookContext& context,
                                           PlumeMeshLodCookJob& job) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    // 실패하면 이 렌더러를 바꾸기 전 값으로 둔 채 돌아간다.
    auto borrowed = context.registry->ResolveForWrite<PlumeMeshRendererProperties>(context.access,
                                                                                   job.renderer);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    PlumeMeshRendererProperties& renderer = *value.Value();
    job.held.Clear();
    if (auto reserved = job.held.TryReserve(renderer.meshes.Size() * MeshLodHeldPerMesh);
        !reserved) {
        return reserved;
    }

    for (usize index = 0; index < renderer.meshes.Size(); ++index) {
        // 예약한 만큼이라 실패하지 않는다.
        (void)job.held.TryPushBack(renderer.meshes[index].lodLevel);
        (void)job.held.TryPushBack(renderer.meshes[index].lodBias);
    }

    Array<PlumeMeshLodUnresolved> unresolved(*allocator_);
    if (auto cached =
            PlumeCacheMeshLodValues(renderer, job.emitterName.View(), job.compiled, unresolved);
        !cached) {
        MeshLodCookPut(renderer, job.held);
        return cached;
    }

    for (const PlumeMeshLodUnresolved& entry : unresolved) {
        if (auto warned = MeshLodCookWarn(context, entry); !warned) {
            MeshLodCookPut(renderer, job.held);
            return warned;
        }
    }

    return Result<void>::Success();
#else
    (void)context;
    (void)job;
    return Result<void>::Failure(ErrorCode::Unsupported);
#endif
}

Result<void> PlumeMeshLodCook::RestoreRange(const CookContext& context, usize count) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    // 하나가 실패해도 나머지는 되돌리고 첫 오류를 알린다.
    Result<void> first = Result<void>::Success();
    for (usize index = 0; index < count; ++index) {
        PlumeMeshLodCookJob& job = jobs_[index];
        auto borrowed = context.registry->ResolveForWrite<PlumeMeshRendererProperties>(
            context.access, job.renderer);
        auto value = borrowed ? borrowed.Value().Get()
                              : Result<PlumeMeshRendererProperties*>::Failure(borrowed.Error());
        if (!value) {
            if (first) {
                first = Result<void>::Failure(value.Error());
            }

            continue;
        }

        MeshLodCookPut(*value.Value(), job.held);
    }

    return first;
#else
    (void)context;
    (void)count;
    return Result<void>::Failure(ErrorCode::Unsupported);
#endif
}

Result<void> PlumeMeshLodCook::Exchange(const CookContext& context) noexcept {
    for (usize index = 0; index < jobs_.Size(); ++index) {
        if (auto exchanged = ExchangeJob(context, jobs_[index]); !exchanged) {
            // 앞쪽 렌더러는 이미 바뀌었다 — 그만큼 되돌리고 알린다.
            (void)RestoreRange(context, index);
            return MeshLodCookFail(context, exchanged.Error());
        }
    }

    return Result<void>::Success();
}

Result<void> PlumeMeshLodCook::Restore(const CookContext& context) noexcept {
    if (auto restored = RestoreRange(context, jobs_.Size()); !restored) {
        return MeshLodCookFail(context, restored.Error());
    }

    return Result<void>::Success();
}

} // namespace rocks
