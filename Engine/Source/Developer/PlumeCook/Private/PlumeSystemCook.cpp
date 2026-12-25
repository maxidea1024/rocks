#include <Base/Compiler.h>

#include <AssetCooker/CookBulkSource.h>
#include <AssetNugget/NuggetKey.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <Object/ObjectRegistry.h>
#include <Plume/PlumeCompiledFormat.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeEmitter.generated.h>
#include <Plume/PlumeEmitter.h>
#include <Plume/PlumeEmitterSlot.h>
#include <Plume/PlumeEmitterVersion.generated.h>
#include <Plume/PlumeEmitterVersion.h>
#include <Plume/PlumeSystem.generated.h>
#include <Plume/PlumeSystem.h>
#include <PlumeCompiler/PlumeCachedCompile.h>
#include <PlumeCompiler/PlumeCompileMessageCode.h>
#include <PlumeCompiler/PlumeCompilerVersion.h>
#include <PlumeCompiler/PlumeSystemAssetRequest.h>
#include <PlumeCompiler/PlumeSystemCompileInputs.h>
#include <PlumeCook/PlumeCutoutBake.h>
#include <PlumeCook/PlumeSystemCook.h>
#include <PlumeCook/PlumeSystemCookVersions.h>
#include <PlumeSchema/PlumeAssetHooks.h>
#include <PlumeSchema/PlumeSchemaCatalog.h>
#include <PlumeTools/PlumeMeshLodCache.h>
#include <PlumeVm/PlumeVmProgram.h>

#include "PlumeCookLog.h"
#include "PlumeCookScriptResolver.h"
#include "PlumeCutoutCook.h"
#include "PlumeMeshLodCook.h"
#include "PlumeNoStoreCompileCache.h"
#include "PlumeNuggetCompileCache.h"

// PlumeSystem 쿠킹 처리기다(Docs/Design/Plume/08-Simulation/08.22-Pu5hWorldAndComponent.ko.md
// 8.22.12절 PU5h3b2).
namespace rocks {

namespace {

Result<void> SystemCookFail(const CookContext& context, AssetDiagnosticCode code, ErrorCode error,
                            uint64 detail = 0, AssetId related = AssetId{}) noexcept {
    if (context.failure != nullptr) {
        *context.failure = AssetDiagnostic{};
        context.failure->code = error == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None : code;
        context.failure->error = error;
        context.failure->asset = context.entry != nullptr ? context.entry->id : AssetId{};
        context.failure->related = related;
        context.failure->detail = detail;
    }

    return Result<void>::Failure(error);
}

Result<void> SystemCookWarn(const CookContext& context, AssetDiagnosticCode code,
                            uint32 setting) noexcept {
    if (context.warnings == nullptr) {
        return Result<void>::Success();
    }

    CookDiagnostic warning;
    warning.warning = true;
    warning.code = code;
    warning.asset = context.entry != nullptr ? context.entry->id : AssetId{};
    warning.setting = setting;
    return context.warnings->TryPushBack(warning);
}

AssetId SystemCookAsset(const CookContext& context) noexcept {
    return context.entry != nullptr ? context.entry->id : AssetId{};
}

#if ROCKS_WITH_EDITOR_DATA

// 메시지 영어 원문이다(PlumeCompileMessageText의 ICU 틀 — {Name} 자리에 subject, '' 는 ').
Result<void> SystemCookMessageText(const PlumeCompileMessage& message, String& out) noexcept {
    constexpr StringView NameArgument = "{Name}";
    const StringView text = PlumeCompileMessageText(message.code);
    usize start = 0;
    usize index = 0;
    while (index < text.ByteCount()) {
        const char letter = text.Data()[index];
        const usize rest = text.ByteCount() - index;
        const bool quote = letter == '\'' && rest >= 2 && text.Data()[index + 1] == '\'';
        const bool name = letter == '{' && rest >= NameArgument.ByteCount() &&
                          text.SliceBytes(index, NameArgument.ByteCount()) == NameArgument;
        if (!quote && !name) {
            ++index;
            continue;
        }

        if (auto appended = out.TryAppend(text.SliceBytes(start, index - start)); !appended) {
            return appended;
        }

        if (quote) {
            if (auto appended = out.TryAppend("'"); !appended) {
                return appended;
            }

            index += 2;
        } else {
            if (auto appended = out.TryAppend(message.subject.View()); !appended) {
                return appended;
            }

            index += NameArgument.ByteCount();
        }

        start = index;
    }

    return out.TryAppend(text.SliceBytes(start, text.ByteCount() - start));
}

// 메시지를 영어 로그로 남긴다(Error → Error, Warning → Warning, 그 밖 Info).
Result<void> SystemCookLogMessage(Allocator& allocator, AssetId asset,
                                  const PlumeCompileMessage& message) noexcept {
    String text(allocator);
    if (auto written = SystemCookMessageText(message, text); !written) {
        return written;
    }

    const uint32 code = static_cast<uint32>(message.code);
    switch (message.severity) {
    case PlumeCompileSeverity::Error:
        Log::Error(LogPlumeCook,
                   "Plume system cook of {Asset}: error {Code} at node {Node} of emitter "
                   "{Emitter}: {Text}",
                   asset, code, message.node, message.emitter, text.View());
        break;
    case PlumeCompileSeverity::Warning:
        Log::Warning(LogPlumeCook,
                     "Plume system cook of {Asset}: warning {Code} at node {Node} of emitter "
                     "{Emitter}: {Text}",
                     asset, code, message.node, message.emitter, text.View());
        break;
    default:
        Log::Info(LogPlumeCook,
                  "Plume system cook of {Asset}: message {Code} at node {Node} of emitter "
                  "{Emitter}: {Text}",
                  asset, code, message.node, message.emitter, text.View());
        break;
    }

    return Result<void>::Success();
}

// 쓰기 Borrow 안에서 compiled bulk를 교환한다.
Result<void> SwapSystemCompiled(ObjectRegistry& registry, const ObjectAccessContext& access,
                                ObjectHandle handle, BulkDataRef& compiled) noexcept {
    auto borrowed = registry.ResolveForWrite<PlumeSystem>(access, handle);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    const BulkDataRef held = value.Value()->compiled;
    value.Value()->compiled = compiled;
    compiled = held;
    return Result<void>::Success();
}

// handle이 속한 패키지의 AssetId다(진단 related용 — 패키지를 열 수 없으면 null).
AssetId SystemCookHandleAsset(ObjectRegistry& registry, const ObjectAccessContext& access,
                              ObjectHandle handle) noexcept {
    auto outermost = registry.GetOutermost(access, handle);
    if (!outermost) {
        return AssetId{};
    }

    auto package = registry.Resolve<Package>(access, outermost.Value());
    if (!package) {
        return AssetId{};
    }

    auto value = package.Value().Get();
    return value ? value.Value()->Id() : AssetId{};
}

// 이미터 slot 검사 결과다: 실패면 error와 (알면) related가 채워진다.
struct SystemCookSlotCheck {
    ErrorCode error = ErrorCode::None;
    AssetId related{};
};

// slot마다 이미터·고른 버전을 확인하고 시스템 그래프·고른 버전 그래프의 호출 대상을 모은다(Borrow는
// 이 함수 안 — 반환 뒤 다른 패키지를 열 수 있다).
Result<void> SystemCookCheckEmitters(ObjectRegistry& registry, const ObjectAccessContext& access,
                                     ObjectHandle asset, Allocator& allocator,
                                     SystemCookSlotCheck& check, Array<Guid>& roots) noexcept {
    auto borrowed = registry.Resolve<PlumeSystem>(access, asset);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto system = borrowed.Value().Get();
    if (!system) {
        return Result<void>::Failure(system.Error());
    }

    if (auto collected = CollectPlumeCallScripts(system.Value()->graph, allocator, roots);
        !collected) {
        return collected;
    }

    for (usize index = 0; index < system.Value()->emitters.Size(); ++index) {
        const PlumeEmitterSlot& slot = system.Value()->emitters[index];
        const ObjectHandle handle = slot.emitter.Handle();
        if (handle.IsNull()) {
            check.error = ErrorCode::NotFound;
            return Result<void>::Success();
        }

        auto emitterBorrow = registry.Resolve<PlumeEmitter>(access, handle);
        auto emitter = emitterBorrow ? emitterBorrow.Value().Get()
                                     : Result<PlumeEmitter*>::Failure(emitterBorrow.Error());
        if (!emitter) {
            check.error = emitter.Error() == ErrorCode::OutOfMemory ? ErrorCode::OutOfMemory
                                                                    : ErrorCode::NotFound;
            // 다른 타입 객체를 가리키면 그 패키지를 알린다(열 수 없으면 null).
            check.related = SystemCookHandleAsset(registry, access, handle);
            return Result<void>::Success();
        }

        const PlumeEmitter& value = *emitter.Value();
        const Guid wanted = PlumeSlotEmitterVersionId(slot, value);
        const PlumeEmitterVersion* picked = nullptr;
        Borrow<PlumeEmitterVersion> pickedBorrow;
        for (usize at = 0; at < value.versions.Size() && picked == nullptr; ++at) {
            auto version = registry.Resolve<PlumeEmitterVersion>(access, value.versions[at]);
            if (!version) {
                continue;
            }

            auto versionValue = version.Value().Get();
            if (versionValue && versionValue.Value()->version.id == wanted) {
                picked = versionValue.Value();
                pickedBorrow = Move(version.Value());
            }
        }

        if (picked == nullptr) {
            check.error = ErrorCode::NotFound;
            check.related = value.Id();
            return Result<void>::Success();
        }

        if (auto collected = CollectPlumeCallScripts(picked->graph, allocator, roots); !collected) {
            return collected;
        }
    }

    SortUniquePlumeCallScripts(roots);
    return Result<void>::Success();
}

// slot마다 이미터 사본의 cutout 대상을 모은다(시스템 Borrow는 핸들을 모으는 동안만 — 빈 참조
// slot은 이미터 검사가 이미 거른다).
Result<void> SystemCookCollectCutouts(const CookContext& context, ObjectHandle asset,
                                      PlumeCutoutCook& cutouts) noexcept {
    Array<ObjectHandle> emitters(*context.allocator);
    {
        auto borrowed = context.registry->Resolve<PlumeSystem>(context.access, asset);
        auto system =
            borrowed ? borrowed.Value().Get() : Result<PlumeSystem*>::Failure(borrowed.Error());
        if (!system) {
            return SystemCookFail(context, AssetDiagnosticCode::None, system.Error());
        }

        for (usize index = 0; index < system.Value()->emitters.Size(); ++index) {
            const ObjectHandle handle = system.Value()->emitters[index].emitter.Handle();
            if (handle.IsNull()) {
                continue;
            }

            if (auto pushed = emitters.TryPushBack(handle); !pushed) {
                return SystemCookFail(context, AssetDiagnosticCode::None, pushed.Error());
            }
        }
    }

    // 시스템 패키지 안 사본만 굽는다(10.13.4절) — 다른 이미터 패키지는 그 패키지 쿠킹 몫이다.
    for (const ObjectHandle emitter : emitters) {
        auto outermost = context.registry->GetOutermost(context.access, emitter);
        if (!outermost) {
            return SystemCookFail(context, AssetDiagnosticCode::None, outermost.Error());
        }

        if (outermost.Value() != context.package) {
            continue;
        }

        if (auto collected = cutouts.CollectEmitter(context, emitter); !collected) {
            return collected;
        }
    }

    return Result<void>::Success();
}

// slot 이미터 사본 하나의 LOD 모으기 입력이다.
struct SystemCookLodEmitter {
    ObjectHandle emitter;
    Name name;
    Guid version;
};

// slot 이미터 사본의 Mesh LOD 값을 모은다(10.17.2절 — 시스템 패키지 안 사본만, 실행에 쓰는 판만
// compiled 기록을 쓴다).
Result<void> SystemCookCollectLods(const CookContext& context, ObjectHandle asset,
                                   const PlumeCompiledSystemData& compiled,
                                   PlumeMeshLodCook& lods) noexcept {
    ObjectRegistry& registry = *context.registry;
    const ObjectAccessContext& access = context.access;
    Array<SystemCookLodEmitter> emitters(*context.allocator);
    {
        auto borrowed = registry.Resolve<PlumeSystem>(access, asset);
        auto system =
            borrowed ? borrowed.Value().Get() : Result<PlumeSystem*>::Failure(borrowed.Error());
        if (!system) {
            return SystemCookFail(context, AssetDiagnosticCode::None, system.Error());
        }

        for (usize index = 0; index < system.Value()->emitters.Size(); ++index) {
            const PlumeEmitterSlot& slot = system.Value()->emitters[index];
            const ObjectHandle handle = slot.emitter.Handle();
            if (handle.IsNull()) {
                continue;
            }

            auto emitterBorrow = registry.Resolve<PlumeEmitter>(access, handle);
            auto emitter = emitterBorrow ? emitterBorrow.Value().Get()
                                         : Result<PlumeEmitter*>::Failure(emitterBorrow.Error());
            if (!emitter) {
                return SystemCookFail(context, AssetDiagnosticCode::None, emitter.Error());
            }

            // 꺼진 slot은 이미터 단계 기록이 없으므로 기록을 쓰지 않는다(binding 기본값 —
            // 쓰지 않는 binding을 경고하지 않는다, PUD234).
            const SystemCookLodEmitter entry{
                handle, slot.name,
                slot.enabled ? PlumeSlotEmitterVersionId(slot, *emitter.Value()) : Guid{}};
            if (auto pushed = emitters.TryPushBack(entry); !pushed) {
                return SystemCookFail(context, AssetDiagnosticCode::None, pushed.Error());
            }
        }
    }

    for (const SystemCookLodEmitter& entry : emitters) {
        auto outermost = registry.GetOutermost(access, entry.emitter);
        if (!outermost) {
            return SystemCookFail(context, AssetDiagnosticCode::None, outermost.Error());
        }

        if (outermost.Value() != context.package) {
            continue;
        }

        auto lease = registry.Names()->Acquire(entry.name);
        if (!lease) {
            return SystemCookFail(context, AssetDiagnosticCode::None, lease.Error());
        }

        if (auto collected = lods.CollectEmitter(context, entry.emitter, lease.Value().View(),
                                                 entry.version, &compiled);
            !collected) {
            return collected;
        }
    }

    return Result<void>::Success();
}

// 4–6단계(요청·컴파일·메시지)다. 성공하면 format에 결과 형식 byte를 둔다. 해석기·입력(자산
// Borrow)은 이 함수 지역이라 반환 뒤 시스템을 쓰기로 빌릴 수 있다.
Result<void> SystemCookCompile(CookContext& context, Allocator& allocator,
                               const nodegraph::NodeTypeRegistry& types, ObjectHandle asset,
                               Span<const Guid> roots, Array<uint8>& format) noexcept {
    ObjectRegistry& registry = *context.registry;
    const AssetId id = SystemCookAsset(context);
    PlumeCookScriptResolver resolver(allocator, registry, context.access, *context.dependencies,
                                     id);
    if (auto opened = resolver.Open(roots); !opened) {
        return SystemCookFail(context, AssetDiagnosticCode::None, opened.Error());
    }

    PlumeSystemCompileInputs inputs(types);
    if (auto built = BuildPlumeSystemCompileRequest(registry, asset, true, inputs); !built) {
        return SystemCookFail(context, AssetDiagnosticCode::None, built.Error());
    }

    inputs.scripts = &resolver;
    PlumeNoStoreCompileCache none;
    Optional<PlumeNuggetCompileCache> nuggets;
    if (context.nuggets != nullptr) {
        nuggets.Emplace(allocator, *context.nuggets, PlumeSystemCookProcessorId,
                        context.verifyNuggets);
    }

    PlumeCompileCache& cache = nuggets.HasValue() ? static_cast<PlumeCompileCache&>(*nuggets)
                                                  : static_cast<PlumeCompileCache&>(none);
    auto compiled = CompilePlumeSystemCached(inputs.Request(), cache);
    if (!compiled) {
        return SystemCookFail(context, AssetDiagnosticCode::None, compiled.Error());
    }

    if (nuggets.HasValue() && nuggets->Mismatched()) {
        return SystemCookFail(context, AssetDiagnosticCode::NuggetMismatch,
                              ErrorCode::InvalidArgument);
    }

    if (nuggets.HasValue() && nuggets->FirstError() != ErrorCode::None) {
        if (context.nuggets->IsRequired()) {
            return SystemCookFail(context, AssetDiagnosticCode::None, nuggets->FirstError());
        }

        Log::Warning(LogPlumeCook, "Plume system cook nugget cache failed for {Asset} ({Error})",
                     id, ErrorCodeName(nuggets->FirstError()));
    }

    uint64 firstError = 0;
    bool sawError = false;
    for (const PlumeCompileMessage& message : compiled.Value().messages) {
        if (auto logged = SystemCookLogMessage(allocator, id, message); !logged) {
            return SystemCookFail(context, AssetDiagnosticCode::None, logged.Error());
        }

        if (message.severity == PlumeCompileSeverity::Warning) {
            if (auto warned =
                    SystemCookWarn(context, AssetDiagnosticCode::PlumeSystemCompileWarning,
                                   static_cast<uint32>(message.code));
                !warned) {
                return SystemCookFail(context, AssetDiagnosticCode::None, warned.Error());
            }
        }

        if (message.severity == PlumeCompileSeverity::Error && !sawError) {
            sawError = true;
            firstError = static_cast<uint64>(message.code);
        }
    }

    if (!compiled.Value().succeeded) {
        return SystemCookFail(context, AssetDiagnosticCode::PlumeSystemCompileFailed,
                              ErrorCode::InvalidArgument, firstError);
    }

    format = Move(compiled.Value().format);
    return Result<void>::Success();
}

#endif

} // namespace

PlumeSystemCookVersions CurrentPlumeSystemCookVersions() noexcept {
    PlumeSystemCookVersions versions;
    versions.compiler = PlumeCompilerVersion;
    versions.compiledFormat = PlumeCompiledFormatVersion;
    versions.vmFormat = PlumeVmFormatVersion;
    versions.vmOpTable = PlumeVmOpTableVersion;
    versions.cutoutBake = PlumeCutoutBakeVersion;
    versions.meshLodCache = PlumeMeshLodCacheVersion;
    return versions;
}

void WritePlumeSystemCookSettings(NuggetKeyWriter& writer,
                                  const PlumeSystemCookVersions& versions) noexcept {
    writer.WriteU32(versions.compiler);
    writer.WriteU32(versions.compiledFormat);
    writer.WriteU32(versions.vmFormat);
    writer.WriteU32(versions.vmOpTable);
    writer.WriteU32(versions.cutoutBake);
    writer.WriteU32(versions.meshLodCache);
}

void PlumeSystemCookProcessor::WriteSettingsKey(NuggetKeyWriter& writer,
                                                const AssetIndexEntry& entry) const noexcept {
    (void)entry;
    WritePlumeSystemCookSettings(writer, CurrentPlumeSystemCookVersions());
}

Result<void> PlumeSystemCookProcessor::Cook(CookContext& context) const noexcept {
#if ROCKS_WITH_EDITOR_DATA
    Allocator& allocator = *context.allocator;
    ObjectRegistry& registry = *context.registry;
    const ObjectAccessContext& access = context.access;
    // 1) 대표 에셋 타입과 문맥이다.
    auto asset = registry.FindChild(access, context.package, "");
    if (!asset) {
        return SystemCookFail(context, AssetDiagnosticCode::None, asset.Error());
    }

    auto type = registry.AcquireType(access, asset.Value());
    if (!type) {
        return SystemCookFail(context, AssetDiagnosticCode::None, type.Error());
    }

    if (type.Value().Id() != TypeIdOf<PlumeSystem>()) {
        return SystemCookFail(context, AssetDiagnosticCode::TypeMismatch, ErrorCode::TypeMismatch);
    }

    if (registry.Names() == nullptr || context.bulkSource == nullptr ||
        context.dependencies == nullptr) {
        return SystemCookFail(context, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    // 2) 노드 타입 등록표와 Plume schema다(원본 가져오기와 같이 이 호출 동안 — 같은 lease).
    nodegraph::NodeTypeRegistry types(*allocator_, *registry.Names());
    if (auto initialized = types.Initialize(); !initialized) {
        return SystemCookFail(context, AssetDiagnosticCode::None, initialized.Error());
    }

    PlumeSchemaCatalog catalog(*allocator_);
    if (auto registered = catalog.Register(types, ModuleLease()); !registered) {
        return SystemCookFail(context, AssetDiagnosticCode::None, registered.Error());
    }

    // 3) 이미터 검사와 호출 대상 모으기.
    Array<uint8> format(allocator);
    Result<void> compiled = Result<void>::Success();
    {
        SystemCookSlotCheck check;
        Array<Guid> roots(allocator);
        if (auto checked =
                SystemCookCheckEmitters(registry, access, asset.Value(), allocator, check, roots);
            !checked) {
            compiled = SystemCookFail(context, AssetDiagnosticCode::None, checked.Error());
        } else if (check.error == ErrorCode::OutOfMemory) {
            compiled = SystemCookFail(context, AssetDiagnosticCode::None, check.error);
        } else if (check.error != ErrorCode::None) {
            compiled = SystemCookFail(context, AssetDiagnosticCode::MissingDependency, check.error,
                                      0, check.related);
        } else {
            // 4–6) 해석기 미리 열기·요청·컴파일·메시지.
            compiled =
                SystemCookCompile(context, allocator, types, asset.Value(), roots.View(), format);
        }
    }

    auto unregistered = catalog.Unregister(types);
    if (!compiled) {
        return compiled;
    }

    if (!unregistered) {
        return SystemCookFail(context, AssetDiagnosticCode::None, unregistered.Error());
    }

    // 7) slot 이미터 사본의 cutout 굽기(10.13.4절 — 시스템 패키지 하위 객체, 실패 진단은 공용
    // 단계가 채운다).
    PlumeCutoutCook cutouts(allocator);
    if (auto collected = SystemCookCollectCutouts(context, asset.Value(), cutouts); !collected) {
        return collected;
    }

    if (auto baked = cutouts.Bake(context); !baked) {
        return baked;
    }

    // 8) slot 이미터 사본의 Mesh LOD 값(10.17.2절 — 컴파일 결과의 static 변수 기록).
    PlumeCompiledSystemData compiledData;
    if (auto read = ReadPlumeCompiledSystemData(format.View(), compiledData); !read) {
        return SystemCookFail(context, AssetDiagnosticCode::None, read.Error());
    }

    PlumeMeshLodCook lods(allocator);
    if (auto collected = SystemCookCollectLods(context, asset.Value(), compiledData, lods);
        !collected) {
        return collected;
    }

    // 9) 형식 byte·cutout·LOD 값을 교환해 쓰고, 성공·실패 모두 다시 교환한다.
    CookChainedBulkSource bulk(allocator, context.bulkSource);
    auto added = bulk.Add(format.View());
    if (!added) {
        return SystemCookFail(context, AssetDiagnosticCode::None, added.Error());
    }

    BulkDataRef held = added.Value();
    if (auto swapped = SwapSystemCompiled(registry, access, asset.Value(), held); !swapped) {
        return SystemCookFail(context, AssetDiagnosticCode::None, swapped.Error());
    }

    if (auto exchanged = cutouts.Exchange(context); !exchanged) {
        (void)SwapSystemCompiled(registry, access, asset.Value(), held);
        return exchanged;
    }

    if (auto exchanged = lods.Exchange(context); !exchanged) {
        (void)cutouts.Restore(context);
        (void)SwapSystemCompiled(registry, access, asset.Value(), held);
        return exchanged;
    }

    CookContext write = context;
    write.bulkSource = &bulk;
    Result<void> cooked = WriteCookedPackage(write, 0);
    // 되돌리기 실패는 에디터 객체에 쿠킹 값이 남은 것이라 쓰기 오류보다 먼저 알린다.
    auto lodsRestored = lods.Restore(context);
    auto cutoutsRestored = cutouts.Restore(context);
    if (auto restored = SwapSystemCompiled(registry, access, asset.Value(), held); !restored) {
        return SystemCookFail(context, AssetDiagnosticCode::None, restored.Error());
    }

    if (!lodsRestored) {
        return lodsRestored;
    }

    if (!cutoutsRestored) {
        return cutoutsRestored;
    }

    return cooked;
#else
    return SystemCookFail(context, AssetDiagnosticCode::None, ErrorCode::Unsupported);
#endif
}

Result<void> RegisterPlumeSystemCookProcessor(void* state, CookProcessorTable& table) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return table.Register(TypeIdOf<PlumeSystem>(),
                          *static_cast<const PlumeSystemCookProcessor*>(state));
}

} // namespace rocks
