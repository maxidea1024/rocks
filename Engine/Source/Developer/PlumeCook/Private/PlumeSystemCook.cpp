#include <Base/Compiler.h>

#include <AssetCooker/CookBulkSource.h>
#include <AssetNugget/NuggetKey.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <Object/ObjectRegistry.h>
#include <Plume/PlumeCollectionOverrides.h>
#include <Plume/PlumeCompiledFormat.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeDataPort.generated.h>
#include <Plume/PlumeEmitter.generated.h>
#include <Plume/PlumeEmitter.h>
#include <Plume/PlumeEmitterSlot.h>
#include <Plume/PlumeEmitterVersion.generated.h>
#include <Plume/PlumeEmitterVersion.h>
#include <Plume/PlumeParameterCollection.generated.h>
#include <Plume/PlumeParameterCollection.h>
#include <Plume/PlumePortRegistry.h>
#include <Plume/PlumeSystem.generated.h>
#include <Plume/PlumeSystem.h>
#include <Plume/PlumeTypeLayout.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeCompiler/PlumeCachedCompile.h>
#include <PlumeCompiler/PlumeCompileMessageCode.h>
#include <PlumeCompiler/PlumeCompileMessageFormat.h>
#include <PlumeCompiler/PlumeCompilerVersion.h>
#include <PlumeCompiler/PlumeSystemAssetRequest.h>
#include <PlumeCompiler/PlumeSystemCompileInputs.h>
#include <PlumeCook/PlumeCollectPortEmitterDependencies.h>
#include <PlumeCook/PlumeCutoutBake.h>
#include <PlumeCook/PlumeMakePortObjects.h>
#include <PlumeCook/PlumeSystemCook.h>
#include <PlumeCook/PlumeSystemCookVersions.h>
#include <PlumeSchema/PlumeAssetHooks.h>
#include <PlumeSchema/PlumeSchemaCatalog.h>
#include <PlumeTools/PlumeMeshLodCache.h>
#include <PlumeSchema/PlumeCollectionTags.h>
#include <PlumeSchema/PlumeCookOutTags.h>
#include <PlumeVm/PlumeVmProgram.h>
#include <TargetProfiles/TargetProfile.h>

#include "PlumeCookCollectionReads.h"
#include "PlumeCookCollectionResolver.h"
#include "PlumeCookCollectionUse.h"
#include "PlumeCookLog.h"
#include "PlumeCookPortChecks.h"
#include "PlumeCookScriptResolver.h"
#include "PlumeCutoutCook.h"
#include "PlumeMeshLodCook.h"
#include "PlumeNoStoreCompileCache.h"
#include "PlumeNuggetCompileCache.h"
#include "PlumeStaticSwitchCook.h"
#include "PlumeSystemRendererExclusion.h"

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

// 메시지 영어 원문이다(PlumeCompileMessageSourceText의 ICU 틀 — {Name} 자리에 subject,
// {Detail}·{Suggestion} 자리에 detail·suggestion, '' 는 ').
Result<void> SystemCookMessageText(const PlumeCompileMessage& message, String& out) noexcept {
    struct Argument {
        StringView name;
        StringView value;
    };

    const Argument arguments[] = {{"{Name}", message.subject.View()},
                                  {"{Detail}", message.detail.View()},
                                  {"{Suggestion}", message.suggestion.View()}};
    const StringView text = PlumeCompileMessageSourceText(message);
    usize start = 0;
    usize index = 0;
    while (index < text.ByteCount()) {
        const char letter = text.Data()[index];
        const usize rest = text.ByteCount() - index;
        const bool quote = letter == '\'' && rest >= 2 && text.Data()[index + 1] == '\'';
        const Argument* argument = nullptr;
        if (letter == '{') {
            for (const Argument& candidate : arguments) {
                if (rest >= candidate.name.ByteCount() &&
                    text.SliceBytes(index, candidate.name.ByteCount()) == candidate.name) {
                    argument = &candidate;
                    break;
                }
            }
        }

        if (!quote && argument == nullptr) {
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
            if (auto appended = out.TryAppend(argument->value); !appended) {
                return appended;
            }

            index += argument->name.ByteCount();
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

// 쓰기 Borrow 안에서 portObjects를 held와 교환한다(9.9.6절 — 사본 handle ↔ 에디터 값).
Result<void> SwapSystemPortObjects(ObjectRegistry& registry, const ObjectAccessContext& access,
                                   ObjectHandle handle, Array<ObjectHandle>& held) noexcept {
    auto borrowed = registry.ResolveForWrite<PlumeSystem>(access, handle);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    PlumeSystem& system = *value.Value();
    Array<ObjectHandle> previous(held.GetAllocator());
    for (usize index = 0; index < system.portObjects.Size(); ++index) {
        if (auto pushed = previous.TryPushBack(system.portObjects[index]); !pushed) {
            return pushed;
        }
    }

    if (auto assigned = registry.AssignReferences(access, handle, system.portObjects, held.View());
        !assigned) {
        return assigned;
    }

    held = Move(previous);
    return Result<void>::Success();
}

// 쓰기 Borrow 안에서 parameterCollections를 held와 교환한다(12.11.9절 — 형식 컬렉션 표 차례 ↔
// 에디터 값).
Result<void> SwapSystemCollections(ObjectRegistry& registry, const ObjectAccessContext& access,
                                   ObjectHandle handle, Array<ObjectHandle>& held) noexcept {
    auto borrowed = registry.ResolveForWrite<PlumeSystem>(access, handle);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    PlumeSystem& system = *value.Value();
    Array<ObjectHandle> previous(held.GetAllocator());
    for (usize index = 0; index < system.parameterCollections.Size(); ++index) {
        if (auto pushed = previous.TryPushBack(system.parameterCollections[index]); !pushed) {
            return pushed;
        }
    }

    if (auto assigned =
            registry.AssignReferences(access, handle, system.parameterCollections, held.View());
        !assigned) {
        return assigned;
    }

    held = Move(previous);
    return Result<void>::Success();
}

// 포트 객체 사본의 주인 찾기다(9.9.6절): 시스템, slot 이미터의 고른 판(찾을 때마다 빌리고 놓음),
// 해석기가 푼 스크립트 판 기록, 컬렉션 찾기가 모은 컬렉션 포트 객체(12.11.6절).
class SystemCookOwners final : public PlumePortOwnerLookup {
public:
    SystemCookOwners(ObjectRegistry& registry, const ObjectAccessContext& access,
                     ObjectHandle system, Span<const PlumeCookResolvedVersion> versions,
                     Span<const PlumeCookCollectionPort> collectionPorts) noexcept
        : registry_(&registry), access_(&access), system_(system), versions_(versions),
          collectionPorts_(collectionPorts) {
    }

    Result<ObjectHandle> FindSystem() const noexcept override {
        return Result<ObjectHandle>::Success(system_);
    }

    Result<ObjectHandle> FindEmitter(int32 slot) const noexcept override {
        auto borrowed = registry_->Resolve<PlumeSystem>(*access_, system_);
        if (!borrowed) {
            return Result<ObjectHandle>::Failure(borrowed.Error());
        }

        auto system = borrowed.Value().Get();
        if (!system) {
            return Result<ObjectHandle>::Failure(system.Error());
        }

        if (slot < 0 || static_cast<usize>(slot) >= system.Value()->emitters.Size()) {
            return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
        }

        const PlumeEmitterSlot& entry = system.Value()->emitters[static_cast<usize>(slot)];
        auto emitterBorrow = registry_->Resolve<PlumeEmitter>(*access_, entry.emitter.Handle());
        if (!emitterBorrow) {
            return Result<ObjectHandle>::Failure(emitterBorrow.Error());
        }

        auto emitter = emitterBorrow.Value().Get();
        if (!emitter) {
            return Result<ObjectHandle>::Failure(emitter.Error());
        }

        const Guid wanted = PlumeSlotEmitterVersionId(entry, *emitter.Value());
        for (usize index = 0; index < emitter.Value()->versions.Size(); ++index) {
            const ObjectHandle candidate = emitter.Value()->versions[index];
            auto version = registry_->Resolve<PlumeEmitterVersion>(*access_, candidate);
            auto versionValue = version ? version.Value().Get()
                                        : Result<PlumeEmitterVersion*>::Failure(version.Error());
            if (versionValue && versionValue.Value()->version.id == wanted) {
                return Result<ObjectHandle>::Success(candidate);
            }
        }

        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    Result<ObjectHandle> FindScript(AssetId script, Guid version) const noexcept override {
        for (const PlumeCookResolvedVersion& resolved : versions_) {
            if (resolved.script == script && resolved.version == version) {
                return Result<ObjectHandle>::Success(resolved.handle);
            }
        }

        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    Result<ObjectHandle> FindCollectionPortObject(StringView name) const noexcept override {
        for (const PlumeCookCollectionPort& port : collectionPorts_) {
            if (EqualsIgnoringAsciiCase(port.name.View(), name)) {
                return Result<ObjectHandle>::Success(port.object);
            }
        }

        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

private:
    ObjectRegistry* registry_;
    const ObjectAccessContext* access_;
    ObjectHandle system_;
    Span<const PlumeCookResolvedVersion> versions_;
    Span<const PlumeCookCollectionPort> collectionPorts_;
};

// 사본을 모두 Discard한다(이름을 바로 비워 같은 Registry의 다음 쿠킹이 같은 이름을 쓴다).
void SystemCookDiscardPorts(ObjectRegistry& registry, const ObjectAccessContext& access,
                            PlumePortObjects& objects) noexcept {
    for (RootRef<PlumeDataPort>& object : objects.objects) {
        const ObjectHandle handle = object.Handle();
        object.Reset();
        if (!handle.IsNull()) {
            if (auto discarded = registry.Discard(access, handle); !discarded) {
                Log::Error(LogPlumeCook, "Plume port object copy could not be discarded ({Error})",
                           ErrorCodeName(discarded.Error()));
            }
        }
    }

    objects.objects.Clear();
}

// 되돌리기 뒤 사본을 놓는다(9.9.6절 쿠킹 차례 5). portObjects 되돌리기(restored)가 실패해
// 에디터 시스템이 아직 사본을 가리키면 먼저 비운다. 비우지도 못하면 Discard하지 않고 RootRef만
// 놓는다(에디터 객체가 Discard된 객체를 가리키지 않게 — 오류는 부르는 쪽이 돌려준다).
void SystemCookReleasePorts(ObjectRegistry& registry, const ObjectAccessContext& access,
                            ObjectHandle handle, bool restored,
                            PlumePortObjects& objects) noexcept {
    if (!restored) {
        auto borrowed = registry.ResolveForWrite<PlumeSystem>(access, handle);
        auto system =
            borrowed ? borrowed.Value().Get() : Result<PlumeSystem*>::Failure(borrowed.Error());
        auto cleared = system
                           ? registry.AssignReferences(access, handle, system.Value()->portObjects,
                                                       Span<const ObjectHandle>())
                           : Result<void>::Failure(system.Error());
        if (!cleared) {
            Log::Error(LogPlumeCook,
                       "Plume port object copies were kept because the system still refers to "
                       "them ({Error})",
                       ErrorCodeName(cleared.Error()));
            for (RootRef<PlumeDataPort>& object : objects.objects) {
                object.Reset();
            }

            objects.objects.Clear();
            return;
        }
    }

    SystemCookDiscardPorts(registry, access, objects);
}

// 진단 주인의 related 에셋이다(시스템 — 이 에셋, 이미터 — slot id, 스크립트 — 스크립트 id).
AssetId SystemCookIssueRelated(const CookContext& context, ObjectHandle asset,
                               const PlumePortOwnerIssue& line) noexcept {
    if (line.owner == PlumePortOwnerKind::Script) {
        return line.script;
    }

    if (line.owner != PlumePortOwnerKind::Emitter) {
        return SystemCookAsset(context);
    }

    auto borrowed = context.registry->Resolve<PlumeSystem>(context.access, asset);
    auto system =
        borrowed ? borrowed.Value().Get() : Result<PlumeSystem*>::Failure(borrowed.Error());
    if (!system || line.emitter < 0 ||
        static_cast<usize>(line.emitter) >= system.Value()->emitters.Size()) {
        return AssetId{};
    }

    return AssetId{system.Value()->emitters[static_cast<usize>(line.emitter)].id};
}

// 기본값 표 진단을 쿠킹 진단으로 옮긴다(9.9.6절 표): 쓰는 원소는 Error(첫 줄), 쓰지 않는 시스템·
// 이미터 원소는 경고.
Result<void> SystemCookPortIssues(const CookContext& context, ObjectHandle asset,
                                  const PlumePortObjects& objects) noexcept {
    for (const PlumePortOwnerIssue& line : objects.issues) {
        const uint32 kind = static_cast<uint32>(line.issue.kind);
        if (line.used) {
            Log::Error(LogPlumeCook,
                       "Plume system cook of {Asset}: port default {Index} of node {Node} is "
                       "invalid ({Kind})",
                       SystemCookAsset(context), line.issue.index, line.issue.node, kind);
            return SystemCookFail(context, AssetDiagnosticCode::PlumePortDefaultInvalid,
                                  ErrorCode::InvalidArgument, kind,
                                  SystemCookIssueRelated(context, asset, line));
        }

        if (line.owner == PlumePortOwnerKind::Script) {
            continue;
        }

        if (auto warned =
                SystemCookWarn(context, AssetDiagnosticCode::PlumePortDefaultUnused, kind);
            !warned) {
            return SystemCookFail(context, AssetDiagnosticCode::None, warned.Error());
        }
    }

    // 렌더러 정보 포트가 시스템 밖 렌더러를 가리킨다(9.14.6절 — 첫 줄이 Error).
    for (const PlumePortRendererIssue& line : objects.rendererIssues) {
        Log::Error(LogPlumeCook,
                   "Plume system cook of {Asset}: renderer info port {Index} points at a renderer "
                   "outside the system's enabled emitters",
                   SystemCookAsset(context), line.source);
        return SystemCookFail(context, AssetDiagnosticCode::PlumePortRendererOutsideSystem,
                              ErrorCode::InvalidArgument, line.source, SystemCookAsset(context));
    }

    return Result<void>::Success();
}

// User 포트 매개변수 객체 문제의 detail이다(9.9.6절).
constexpr uint64 UserPortParameterNull = 1;
constexpr uint64 UserPortParameterClassMismatch = 2;

// User 근원마다 PlumeParameterArchive 차례(Object·DataPort 매개변수의 k번째)의 userParameterObjects
// 원소가 null이 아니고 class가 근원 타입의 objectType과 같은지 본다. 맞는 객체는 근원 차례로
// userPorts 뒤에 더한다(로드 의존 모으기 — 9.20.4절).
Result<void> SystemCookCheckUserPorts(const CookContext& context, ObjectHandle asset,
                                      const PlumeCompiledSystemData& compiled,
                                      Array<ObjectHandle>& userPorts) noexcept {
    ObjectRegistry& registry = *context.registry;
    const ObjectAccessContext& access = context.access;
    NamePool* namePool = registry.Names();
    if (namePool == nullptr) {
        return SystemCookFail(context, AssetDiagnosticCode::None, ErrorCode::Unsupported);
    }

    NamePool& names = *namePool;
    auto borrowed = registry.Resolve<PlumeSystem>(access, asset);
    auto system =
        borrowed ? borrowed.Value().Get() : Result<PlumeSystem*>::Failure(borrowed.Error());
    if (!system) {
        return SystemCookFail(context, AssetDiagnosticCode::None, system.Error());
    }

    const PlumeSystem& value = *system.Value();
    for (const PlumeCompiledPortSourceData& source : compiled.portSources) {
        if (source.kind != PlumePortSourceKind::User) {
            continue;
        }

        const PlumePortClassDesc* desc = PlumePortRegistry::Find(source.type);
        if (desc == nullptr) {
            return SystemCookFail(context, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
        }

        ObjectHandle object;
        bool found = false;
        usize nextObject = 0;
        for (const PlumeStoredParameter& stored : value.userParameters) {
            auto typeText = names.Acquire(stored.type);
            if (!typeText) {
                return SystemCookFail(context, AssetDiagnosticCode::None, typeText.Error());
            }

            auto type = PlumeTypeRegistry::Find(typeText.Value().View());
            const PlumeTypeLayout* layout =
                type ? PlumeTypeRegistry::Layout(type.Value()) : nullptr;
            if (layout == nullptr || (layout->typeClass != PlumeTypeClass::Object &&
                                      layout->typeClass != PlumeTypeClass::DataPort)) {
                continue;
            }

            auto nameText = names.Acquire(stored.name);
            if (!nameText) {
                return SystemCookFail(context, AssetDiagnosticCode::None, nameText.Error());
            }

            if (EqualsIgnoringAsciiCase(nameText.Value().View(), source.name.View())) {
                found = true;
                object = nextObject < value.userParameterObjects.Size()
                             ? value.userParameterObjects[nextObject]
                             : ObjectHandle{};
                break;
            }

            ++nextObject;
        }

        uint64 problem = 0;
        if (!found || object.IsNull()) {
            problem = UserPortParameterNull;
        } else {
            auto objectType = registry.AcquireType(access, object);
            if (!objectType) {
                const ErrorCode error = objectType.Error();
                if (error != ErrorCode::StaleHandle && error != ErrorCode::Destroyed) {
                    return SystemCookFail(context, AssetDiagnosticCode::None, error);
                }

                problem = UserPortParameterNull;
            } else if (objectType.Value().Id() != desc->objectType) {
                problem = UserPortParameterClassMismatch;
            }
        }

        if (problem != 0) {
            Log::Error(LogPlumeCook,
                       "Plume system cook of {Asset}: user port parameter {Name} has no object of "
                       "its port class ({Problem})",
                       SystemCookAsset(context), source.name.View(), problem);
            return SystemCookFail(context, AssetDiagnosticCode::PlumeUserPortParameterInvalid,
                                  ErrorCode::InvalidArgument, problem);
        }

        if (auto pushed = userPorts.TryPushBack(object); !pushed) {
            return SystemCookFail(context, AssetDiagnosticCode::None, pushed.Error());
        }
    }

    return Result<void>::Success();
}

// 연 포트 로드 의존에서 참조 객체를 찾는다(PlumePortCookFindFunction — user는 CookContext).
// 9.20.4절 검사가 이미 열었으므로 여는 일은 되풀이 없이 연 패키지를 돌려준다.
ObjectHandle SystemCookFindLoaded(void* user, const SoftObjectRef<Object>& reference) noexcept {
    CookContext& context = *static_cast<CookContext*>(user);
    if (reference.IsNull() || !reference.Validate()) {
        return ObjectHandle{};
    }

    auto package = context.dependencies->OpenForReference(reference.asset, nullptr);
    if (!package) {
        return ObjectHandle{};
    }

    auto target =
        context.registry->FindObject(context.access, package.Value(), reference.objectPath.View());
    return target ? target.Value() : ObjectHandle{};
}

// 포트 쿠킹 검사(Docs/Design/Plume/12-GameplayIntegration/12.15-Pu11c1ChannelPorts.ko.md 12.15.9절
// — PUD600)를 돌려 Warning마다 영어 로그와 PlumePortCookWarning 진단을 남긴다. 근원 객체는 Object
// 근원이 사본, User 근원이 userPorts(User 근원 차례), Collection 근원이 컬렉션 포트 객체다.
Result<void> SystemCookRunPortChecks(CookContext& context, Allocator& allocator,
                                     const SystemCookOwners& owners,
                                     const PlumeCompiledSystemData& compiled,
                                     const PlumePortObjects& portObjects,
                                     Span<const ObjectHandle> userPorts,
                                     Span<const PlumeCookCollectionPort> collectionPorts) noexcept {
    ObjectRegistry& registry = *context.registry;
    const ObjectAccessContext& access = context.access;
    Array<ObjectHandle> sources(allocator);
    usize nextUser = 0;
    for (usize index = 0; index < compiled.portSources.Size(); ++index) {
        const PlumeCompiledPortSourceData& source = compiled.portSources[index];
        ObjectHandle object;
        if (source.kind == PlumePortSourceKind::User) {
            object = nextUser < userPorts.Size() ? userPorts[nextUser] : ObjectHandle{};
            ++nextUser;
        } else if (source.kind == PlumePortSourceKind::Collection) {
            for (const PlumeCookCollectionPort& port : collectionPorts) {
                if (EqualsIgnoringAsciiCase(port.name.View(), source.name.View())) {
                    object = port.object;
                }
            }
        } else if (index < portObjects.objects.Size()) {
            object = portObjects.objects[index].Handle();
        }

        if (auto pushed = sources.TryPushBack(object); !pushed) {
            return SystemCookFail(context, AssetDiagnosticCode::None, pushed.Error());
        }
    }

    Array<bool> localSpace(allocator);
    for (usize slot = 0; slot < compiled.emitters.Size(); ++slot) {
        bool local = false;
        if (compiled.emitters[slot].enabled) {
            auto version = owners.FindEmitter(static_cast<int32>(slot));
            if (version) {
                auto borrowed = registry.Resolve<PlumeEmitterVersion>(access, version.Value());
                auto value = borrowed ? borrowed.Value().Get()
                                      : Result<PlumeEmitterVersion*>::Failure(borrowed.Error());
                local = value && value.Value()->localSpace;
            }
        }

        if (auto pushed = localSpace.TryPushBack(local); !pushed) {
            return SystemCookFail(context, AssetDiagnosticCode::None, pushed.Error());
        }
    }

    Array<PlumePortCookWarning> warnings(allocator);
    const PlumeCookPortCheckInput input{.registry = registry,
                                        .access = access,
                                        .compiled = compiled,
                                        .sources = sources.View(),
                                        .localSpace = localSpace.View(),
                                        .find = &SystemCookFindLoaded,
                                        .findUser = &context};
    if (auto checked = PlumeCookRunPortChecks(input, warnings); !checked) {
        return SystemCookFail(context, AssetDiagnosticCode::None, checked.Error());
    }

    for (const PlumePortCookWarning& warning : warnings) {
        Log::Warning(LogPlumeCook, "Plume system cook of {Asset}: {Text}", SystemCookAsset(context),
                     warning.text.View());
        if (auto warned =
                SystemCookWarn(context, AssetDiagnosticCode::PlumePortCookWarning, warning.kind);
            !warned) {
            return SystemCookFail(context, AssetDiagnosticCode::None, warned.Error());
        }
    }

    return Result<void>::Success();
}

// Collection 포트 근원의 실제 객체가 포트 class인지 본다(12.11.6절 — User 포트 검사와 같은 자리·
// 같은 진단 PlumeUserPortParameterInvalid, detail 1 객체 없음·2 class 다름).
Result<void> SystemCookCheckCollectionPorts(const CookContext& context,
                                            const PlumeCompiledSystemData& compiled,
                                            Span<const PlumeCookCollectionPort> ports) noexcept {
    ObjectRegistry& registry = *context.registry;
    for (const PlumeCompiledPortSourceData& source : compiled.portSources) {
        if (source.kind != PlumePortSourceKind::Collection) {
            continue;
        }

        const PlumePortClassDesc* desc = PlumePortRegistry::Find(source.type);
        if (desc == nullptr) {
            return SystemCookFail(context, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
        }

        ObjectHandle object;
        for (const PlumeCookCollectionPort& port : ports) {
            if (EqualsIgnoringAsciiCase(port.name.View(), source.name.View())) {
                object = port.object;
                break;
            }
        }

        uint64 problem = 0;
        if (object.IsNull()) {
            problem = UserPortParameterNull;
        } else {
            auto objectType = registry.AcquireType(context.access, object);
            if (!objectType) {
                const ErrorCode error = objectType.Error();
                if (error != ErrorCode::StaleHandle && error != ErrorCode::Destroyed) {
                    return SystemCookFail(context, AssetDiagnosticCode::None, error);
                }

                problem = UserPortParameterNull;
            } else if (objectType.Value().Id() != desc->objectType) {
                problem = UserPortParameterClassMismatch;
            }
        }

        if (problem != 0) {
            Log::Error(LogPlumeCook,
                       "Plume system cook of {Asset}: parameter collection port parameter {Name} "
                       "has no object of its port class ({Problem})",
                       SystemCookAsset(context), source.name.View(), problem);
            return SystemCookFail(context, AssetDiagnosticCode::PlumeUserPortParameterInvalid,
                                  ErrorCode::InvalidArgument, problem);
        }
    }

    return Result<void>::Success();
}

// 형식 컬렉션 표 차례의 컬렉션 대표 객체를 held에 둔다(12.11.9절 — 찾기가 찾지 않은 컬렉션이 표에
// 있으면 내부 불일치 CorruptData).
Result<void> SystemCookCollectionObjects(const CookContext& context,
                                         const PlumeCompiledSystemData& compiled,
                                         Span<const PlumeCookCollectionAsset> assets,
                                         Array<ObjectHandle>& held) noexcept {
    for (const PlumeCompiledCollectionData& collection : compiled.collections) {
        ObjectHandle found;
        for (const PlumeCookCollectionAsset& asset : assets) {
            if (asset.asset == collection.asset) {
                found = asset.collection;
                break;
            }
        }

        if (found.IsNull()) {
            Log::Error(LogPlumeCook,
                       "Plume system cook of {Asset}: compiled parameter collection {Collection} "
                       "was not opened by the cook",
                       SystemCookAsset(context), collection.asset);
            return SystemCookFail(context, AssetDiagnosticCode::None, ErrorCode::CorruptData);
        }

        if (auto pushed = held.TryPushBack(found); !pushed) {
            return SystemCookFail(context, AssetDiagnosticCode::None, pushed.Error());
        }
    }

    return Result<void>::Success();
}

// 시스템 override 매개변수 컬렉션 인스턴스를 검사한다(Docs/Design/Plume/12-GameplayIntegration/
// 12.12-Pu11a2CollectionRuntime.ko.md 12.12.10절 — 실행 데이터 만들기와 같은 함수). 건너뛴 원소는
// PlumeCollectionOverrideUnused 경고(setting = 문제 종류), 규칙 오류는
// PlumeCollectionOverrideInvalid(detail = 문제 종류)다. 인스턴스 자산은 필드가 ObjectRefArray라
// Hard 의존으로 함께 쿠킹된다.
Result<void> SystemCookCheckCollectionOverrides(const CookContext& context, ObjectHandle asset,
                                                const PlumeCompiledSystemData& compiled) noexcept {
    ObjectRegistry& registry = *context.registry;
    const ObjectAccessContext& access = context.access;
    NamePool* names = registry.Names();
    if (names == nullptr) {
        return SystemCookFail(context, AssetDiagnosticCode::None, ErrorCode::Unsupported);
    }

    auto borrowed = registry.Resolve<PlumeSystem>(access, asset);
    if (!borrowed) {
        return SystemCookFail(context, AssetDiagnosticCode::None, borrowed.Error());
    }

    auto system = borrowed.Value().Get();
    if (!system) {
        return SystemCookFail(context, AssetDiagnosticCode::None, system.Error());
    }

    Array<AssetId> chosen(*context.allocator);
    Array<PlumeCollectionOverrideIssue> issues(*context.allocator);
    // 로그의 시스템 이름은 에셋 경로다(목록 밖 쿠킹이면 빈 이름).
    const StringView name = context.entry != nullptr ? context.entry->path.View() : StringView();
    const Result<void> checked = PlumeCheckCollectionOverrides(
        registry, access, *names, system.Value()->parameterCollectionOverrides.View(),
        compiled.collections.View(), name, chosen, &issues);
    for (const PlumeCollectionOverrideIssue& issue : issues) {
        const bool warning = issue.kind == PlumeCollectionOverrideIssueKind::Empty ||
                             issue.kind == PlumeCollectionOverrideIssueKind::NotRead;
        if (!warning) {
            return SystemCookFail(context, AssetDiagnosticCode::PlumeCollectionOverrideInvalid,
                                  ErrorCode::InvalidArgument, static_cast<uint64>(issue.kind));
        }

        if (auto warned =
                SystemCookWarn(context, AssetDiagnosticCode::PlumeCollectionOverrideUnused,
                               static_cast<uint32>(issue.kind));
            !warned) {
            return SystemCookFail(context, AssetDiagnosticCode::None, warned.Error());
        }
    }

    if (!checked) {
        return SystemCookFail(context, AssetDiagnosticCode::None, checked.Error());
    }

    return Result<void>::Success();
}

// 포트 객체 ports가 내는 로드 의존(PlumeDataPort::CollectLoadDependencies — 9.20.4절)을 쿠킹
// 의존 열기로 찾아 out에 둔다(같은 객체는 한 번, 모은 차례). 에셋을 열지 못하면 그 진단(related =
// 그 에셋), 경로의 객체가 없으면 MissingDependency다.
Result<void> SystemCookLoadDependencies(CookContext& context, Allocator& allocator,
                                        Span<const ObjectHandle> ports,
                                        Array<ObjectHandle>& out) noexcept {
    ObjectRegistry& registry = *context.registry;
    const ObjectAccessContext& access = context.access;
    Array<SoftObjectRef<Object>> references(allocator);
    for (const ObjectHandle port : ports) {
        if (port.IsNull()) {
            continue;
        }

        auto borrowed = registry.Resolve<PlumeDataPort>(access, port);
        auto value =
            borrowed ? borrowed.Value().Get() : Result<PlumeDataPort*>::Failure(borrowed.Error());
        if (!value) {
            return SystemCookFail(context, AssetDiagnosticCode::None, value.Error());
        }

        if (auto listed = value.Value()->CollectLoadDependencies(references); !listed) {
            return SystemCookFail(context, AssetDiagnosticCode::None, listed.Error());
        }
    }

    for (const SoftObjectRef<Object>& reference : references) {
        if (reference.IsNull()) {
            continue;
        }

        if (auto valid = reference.Validate(); !valid) {
            return SystemCookFail(context, AssetDiagnosticCode::None, valid.Error());
        }

        AssetDiagnostic opened;
        auto package = context.dependencies->OpenForReference(reference.asset, &opened);
        if (!package) {
            return SystemCookFail(context, opened.code, package.Error(), 0, reference.asset);
        }

        auto target = registry.FindObject(access, package.Value(), reference.objectPath.View());
        if (!target) {
            Log::Error(LogPlumeCook,
                       "Plume system cook of {Asset}: port load dependency {Path} was not found in "
                       "its asset ({Error})",
                       SystemCookAsset(context), reference.objectPath.View(),
                       ErrorCodeName(target.Error()));
            return SystemCookFail(context, AssetDiagnosticCode::MissingDependency, target.Error(),
                                  0, reference.asset);
        }

        bool seen = false;
        for (const ObjectHandle held : out) {
            seen = seen || held == target.Value();
        }

        if (!seen) {
            if (auto pushed = out.TryPushBack(target.Value()); !pushed) {
                return SystemCookFail(context, AssetDiagnosticCode::None, pushed.Error());
            }
        }
    }

    return Result<void>::Success();
}

// 쓰기 Borrow 안에서 portLoadDependencies를 held와 교환한다(portObjects 교환과 같은 차례).
Result<void> SwapSystemLoadDependencies(ObjectRegistry& registry, const ObjectAccessContext& access,
                                        ObjectHandle handle, Array<ObjectHandle>& held) noexcept {
    auto borrowed = registry.ResolveForWrite<PlumeSystem>(access, handle);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    PlumeSystem& system = *value.Value();
    Array<ObjectHandle> previous(held.GetAllocator());
    for (usize index = 0; index < system.portLoadDependencies.Size(); ++index) {
        if (auto pushed = previous.TryPushBack(system.portLoadDependencies[index]); !pushed) {
            return pushed;
        }
    }

    if (auto assigned =
            registry.AssignReferences(access, handle, system.portLoadDependencies, held.View());
        !assigned) {
        return assigned;
    }

    held = Move(previous);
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

// 포트 이미터 의존(9.10.8절)을 compiled에서 모은다. merge면 slot에 없는 이름을 Warning으로 알리고,
// 요청 이미터마다 판 의존 → 포트 의존(근원 차례) 차례로 중복 없이 dependencies에 담으며, 판 의존에
// 없는 포트 의존이 있었으면 changed가 참이다. merge가 아니면(다시 컴파일 뒤 확인) dependencies에
// 없는 포트 의존이 있으면 changed가 참이다. 속성 읽기(9.16.6절)도 같다: reads는 요청 이미터
// 차례이고, merge면 요청 칸 attributesReadByPorts로 채운 뒤 모은 읽기를 더한다. 요청에 없던 읽기가
// 있으면 changed가 참이다(요청이 다듬기를 보고 ignoreParticleReadsForTrim이 거짓일 때만 — 아니면
// 결과가 같다). 오류: 모으기 오류, compiled slot id가 요청에 없음 CorruptData, OutOfMemory.
Result<void> SystemCookPortDependencies(CookContext& context, Allocator& allocator,
                                        ObjectHandle asset, const PlumeCompiledSystemData& compiled,
                                        Span<const PlumeCookResolvedVersion> versions,
                                        Span<const PlumeCookCollectionPort> collectionPorts,
                                        const PlumeSystemCompileInputs& inputs,
                                        Array<Array<Guid>>& dependencies, Array<bool>& reads,
                                        bool merge, bool& changed) noexcept {
    changed = false;
    const bool readsMatter = inputs.trimAttributes && !inputs.ignoreParticleReadsForTrim;
    const SystemCookOwners owners(*context.registry, context.access, asset, versions,
                                  collectionPorts);
    PlumePortEmitterDependencies found(allocator);
    if (auto collected = PlumeCollectPortEmitterDependencies(*context.registry, context.access,
                                                             compiled, owners, found);
        !collected) {
        return SystemCookFail(context, AssetDiagnosticCode::None, collected.Error());
    }

    if (merge) {
        for (const PlumePortMissingEmitter& missing : found.missing) {
            Log::Warning(LogPlumeCook,
                         "Plume emitter {Emitter} of system {System} depends on emitter "
                         "{Dependency}, which is not in the system",
                         compiled.emitters[static_cast<usize>(missing.emitter)].name.View(),
                         SystemCookAsset(context), missing.dependency.View());
        }

        dependencies.Clear();
        reads.Clear();
        for (const PlumeSystemCompileEmitter& emitter : inputs.emitters) {
            auto added = dependencies.TryEmplaceBack(allocator);
            if (!added || !added.Value()->TryAppend(emitter.emitterDependencies) ||
                !reads.TryPushBack(emitter.attributesReadByPorts)) {
                return SystemCookFail(context, AssetDiagnosticCode::None, ErrorCode::OutOfMemory);
            }
        }
    }

    for (usize slot = 0; slot < found.emitters.Size(); ++slot) {
        const bool read =
            readsMatter && slot < found.attributeReads.Size() && found.attributeReads[slot];
        if (found.emitters[slot].IsEmpty() && !read) {
            continue;
        }

        usize request = inputs.emitters.Size();
        for (usize index = 0; index < inputs.emitters.Size(); ++index) {
            if (inputs.emitters[index].id == compiled.emitters[slot].id) {
                request = index;
                break;
            }
        }

        if (request == inputs.emitters.Size()) {
            Log::Error(LogPlumeCook, "Plume system {Asset} compiled an emitter the request lacks",
                       SystemCookAsset(context));
            return SystemCookFail(context, AssetDiagnosticCode::None, ErrorCode::CorruptData);
        }

        for (const Guid& dependency : found.emitters[slot]) {
            if (dependencies[request].Contains(dependency)) {
                continue;
            }

            changed = true;
            if (merge && !dependencies[request].TryPushBack(dependency)) {
                return SystemCookFail(context, AssetDiagnosticCode::None, ErrorCode::OutOfMemory);
            }
        }

        if (read && !reads[request]) {
            changed = true;
            if (merge) {
                reads[request] = true;
            }
        }
    }

    return Result<void>::Success();
}

// 4–6단계(요청·컴파일·메시지)다. 성공하면 format에 결과 형식 byte를 둔다. 해석기·입력(자산
// Borrow)은 이 함수 지역이라 반환 뒤 시스템을 쓰기로 빌릴 수 있다.
Result<void> SystemCookCompile(CookContext& context, Allocator& allocator,
                               const nodegraph::NodeTypeRegistry& types, ObjectHandle asset,
                               Span<const Guid> roots, Array<uint8>& format,
                               Array<PlumeCookResolvedVersion>& versions,
                               PlumeCookCollectionUse& collections) noexcept {
    ObjectRegistry& registry = *context.registry;
    const AssetId id = SystemCookAsset(context);
    PlumeCookScriptResolver resolver(allocator, registry, context.access, *context.dependencies, id,
                                     context.index);
    if (auto opened = resolver.Open(roots); !opened) {
        return SystemCookFail(context, AssetDiagnosticCode::None, opened.Error());
    }

    // 읽는 컬렉션을 미리 연다(12.11.9절 — 요청이 자산을 빌리기 전, 색인 따라가기와 같은 목록).
    PlumeCookCollectionReads collectionReads(allocator);
    if (context.index != nullptr && context.entry != nullptr) {
        if (auto walked =
                CollectPlumeCookCollectionReads(*context.entry, *context.index, collectionReads);
            !walked) {
            return SystemCookFail(context, AssetDiagnosticCode::None, walked.Error());
        }
    }

    PlumeCookCollectionResolver collectionResolver(allocator, registry, context.access,
                                                   *context.dependencies, id, context.index,
                                                   context.entry, context.excluded);
    if (auto opened = collectionResolver.Open(collectionReads); !opened) {
        return SystemCookFail(context, AssetDiagnosticCode::None, opened.Error());
    }

    PlumeSystemCompileInputs inputs(types);
    if (auto built = BuildPlumeSystemCompileRequest(registry, asset, true, inputs); !built) {
        return SystemCookFail(context, AssetDiagnosticCode::None, built.Error());
    }

    inputs.scripts = &resolver;
    inputs.collections = &collectionResolver;
    PlumeNoStoreCompileCache none;
    Optional<PlumeNuggetCompileCache> nuggets;
    if (context.nuggets != nullptr) {
        nuggets.Emplace(allocator, *context.nuggets, PlumeSystemCookProcessorId,
                        context.verifyNuggets);
    }

    PlumeCompileCache& cache = nuggets.HasValue() ? static_cast<PlumeCompileCache&>(*nuggets)
                                                  : static_cast<PlumeCompileCache&>(none);
    // 컴파일 하나다(메시지는 마지막 컴파일만 보고한다 — 9.10.8절 5단계).
    auto compileOnce = [&]() noexcept -> Result<PlumeCachedCompile> {
        auto compiled = CompilePlumeSystemCached(inputs.Request(), cache);
        if (!compiled) {
            (void)SystemCookFail(context, AssetDiagnosticCode::None, compiled.Error());
            return compiled;
        }

        if (nuggets.HasValue() && nuggets->Mismatched()) {
            (void)SystemCookFail(context, AssetDiagnosticCode::NuggetMismatch,
                                 ErrorCode::InvalidArgument);
            return Result<PlumeCachedCompile>::Failure(ErrorCode::InvalidArgument);
        }

        return compiled;
    };

    auto compiled = compileOnce();
    if (!compiled) {
        return Result<void>::Failure(compiled.Error());
    }

    // 1–4) 첫 컴파일이 성공하면 포트 이미터 의존과 속성 읽기를 모아 요청에 없는 것이 있으면 한 번
    // 다시 컴파일한다(9.10.8절·9.16.6절). 의존 배열은 다시 컴파일이 끝날 때까지 산다(요청이
    // 가리킨다).
    Array<Array<Guid>> dependencies(allocator);
    Array<bool> reads(allocator);
    if (compiled.Value().succeeded) {
        PlumeCompiledSystemData first;
        if (auto read = ReadPlumeCompiledSystemData(compiled.Value().format.View(), first); !read) {
            return SystemCookFail(context, AssetDiagnosticCode::None, read.Error());
        }

        bool added = false;
        if (auto merged = SystemCookPortDependencies(
                context, allocator, asset, first, resolver.ResolvedVersions(),
                collectionResolver.Ports(), inputs, dependencies, reads, true, added);
            !merged) {
            return merged;
        }

        if (added) {
            for (usize index = 0; index < inputs.emitters.Size(); ++index) {
                inputs.emitters[index].emitterDependencies = dependencies[index].View();
                inputs.emitters[index].attributesReadByPorts = reads[index];
            }

            compiled = compileOnce();
            if (!compiled) {
                return Result<void>::Failure(compiled.Error());
            }

            if (compiled.Value().succeeded) {
                PlumeCompiledSystemData second;
                if (auto read = ReadPlumeCompiledSystemData(compiled.Value().format.View(), second);
                    !read) {
                    return SystemCookFail(context, AssetDiagnosticCode::None, read.Error());
                }

                // 근원·객체가 같으니 의존·읽기가 늘지 않는다. 늘면 내부 불일치다.
                bool grew = false;
                if (auto checked = SystemCookPortDependencies(
                        context, allocator, asset, second, resolver.ResolvedVersions(),
                        collectionResolver.Ports(), inputs, dependencies, reads, false, grew);
                    !checked) {
                    return checked;
                }

                if (grew) {
                    Log::Error(LogPlumeCook,
                               "Plume system {Asset} gained emitter dependencies or attribute "
                               "reads on its second compile",
                               id);
                    return SystemCookFail(context, AssetDiagnosticCode::None,
                                          ErrorCode::CorruptData);
                }
            }
        }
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

    // 해석기가 없어지기 전에 푼 스크립트 판을 옮긴다(포트 객체 사본의 주인 찾기 — 9.9.6절).
    for (const PlumeCookResolvedVersion& resolved : resolver.ResolvedVersions()) {
        if (auto pushed = versions.TryPushBack(resolved); !pushed) {
            return SystemCookFail(context, AssetDiagnosticCode::None, pushed.Error());
        }
    }

    // 찾은 컬렉션도 옮긴다(parameterCollections·컬렉션 포트 검사 — 12.11.9절).
    if (auto copied = collectionResolver.CopyUse(collections); !copied) {
        return SystemCookFail(context, AssetDiagnosticCode::None, copied.Error());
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

CookDependencyRule PlumeSystemCookProcessor::ClassifyCookDependency(
    const AssetIndexEntry& entry, const TargetProfile& profile,
    const PackageDependencyEntry& dependency) const noexcept {
    if (dependency.kind != PackageDependencyKind::Hard) {
        return CookDependencyRule::Default;
    }

    const StringView key = profile.plumeCookOutStaticDisabledRenderers ? PlumeCookOutStaticTagKey
                                                                       : PlumeCookOutDisabledTagKey;
    bool marker = false;
    bool listed = false;
    for (const PackageTag& tag : entry.tags) {
        const StringView tagKey = tag.key.View();
        if (tagKey == PlumeCookOutVersionTagKey) {
            marker = marker || PlumeCookOutTagVersion(tag.value.View()) != 0;
            continue;
        }

        if (listed || tagKey != key) {
            continue;
        }

        auto id = AssetId::TryParse(tag.value.View());
        listed = id && id.Value() == dependency.asset;
    }

    if (!marker || !listed) {
        return CookDependencyRule::Default;
    }

    // 같은 에셋을 Soft로도 참조하면 쿠킹이 그 참조를 Hard로 올릴 수 있다(포트 로드 의존 —
    // portLoadDependencies). 저장 태그는 그것을 모르므로 빼지 않는다(10.19.4.2절).
    for (const PackageDependencyEntry& other : entry.dependencies) {
        if (other.kind == PackageDependencyKind::Soft && other.asset == dependency.asset) {
            return CookDependencyRule::Default;
        }
    }

    return CookDependencyRule::Skip;
}

Result<void> PlumeSystemCookProcessor::AppendIndexedCookDependencies(
    const AssetIndexEntry& entry, const AssetIndex& index, Array<AssetId>& out) const noexcept {
    Allocator& allocator = out.GetAllocator();
    PlumeCookCollectionReads reads(allocator);
    if (auto walked = CollectPlumeCookCollectionReads(entry, index, reads); !walked) {
        return walked;
    }

    // 겹친 namespace면 모두 더한다 — 컴파일이 Error를 내도 키·대상은 완전해야 다시 쿠킹이 맞다.
    Array<const AssetIndexEntry*> found(allocator);
    for (const String& space : reads.spaces) {
        found.Clear();
        if (auto listed = index.FindByTag(PlumeCollectionNamespaceTagKey, space.View(), found);
            !listed) {
            return listed;
        }

        for (const AssetIndexEntry* collection : found) {
            bool seen = false;
            for (const AssetId earlier : out) {
                seen = seen || earlier == collection->id;
            }

            if (!seen) {
                if (auto pushed = out.TryPushBack(collection->id); !pushed) {
                    return pushed;
                }
            }
        }
    }

    return Result<void>::Success();
}

namespace {

#if ROCKS_WITH_EDITOR_DATA

// 쿠킹과 다시 고치기 명령이 함께 쓰는 컴파일이다(1–6단계): 대표 에셋 확인, 노드 타입 등록표와
// Plume schema, 이미터 검사, 해석기·요청·컴파일·메시지. asset에 대표 에셋, format에 결과 형식 byte,
// versions에 해석기가 푼 스크립트 판을 둔다.
Result<void> SystemCookCompileAsset(CookContext& context, Allocator& processorAllocator,
                                    ObjectHandle& asset, Array<uint8>& format,
                                    Array<PlumeCookResolvedVersion>& versions,
                                    PlumeCookCollectionUse& collections) noexcept {
    Allocator& allocator = *context.allocator;
    ObjectRegistry& registry = *context.registry;
    const ObjectAccessContext& access = context.access;
    // 1) 대표 에셋 타입과 문맥이다.
    auto found = registry.FindChild(access, context.package, "");
    if (!found) {
        return SystemCookFail(context, AssetDiagnosticCode::None, found.Error());
    }

    auto type = registry.AcquireType(access, found.Value());
    if (!type) {
        return SystemCookFail(context, AssetDiagnosticCode::None, type.Error());
    }

    if (type.Value().Id() != TypeIdOf<PlumeSystem>()) {
        return SystemCookFail(context, AssetDiagnosticCode::TypeMismatch, ErrorCode::TypeMismatch);
    }

    if (registry.Names() == nullptr || context.dependencies == nullptr) {
        return SystemCookFail(context, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    asset = found.Value();
    // 2) 노드 타입 등록표와 Plume schema다(원본 가져오기와 같이 이 호출 동안 — 같은 lease).
    nodegraph::NodeTypeRegistry types(processorAllocator, *registry.Names());
    if (auto initialized = types.Initialize(); !initialized) {
        return SystemCookFail(context, AssetDiagnosticCode::None, initialized.Error());
    }

    PlumeSchemaCatalog catalog(processorAllocator);
    if (auto registered = catalog.Register(types, ModuleLease()); !registered) {
        return SystemCookFail(context, AssetDiagnosticCode::None, registered.Error());
    }

    // 3) 이미터 검사와 호출 대상 모으기.
    Result<void> compiled = Result<void>::Success();
    {
        SystemCookSlotCheck check;
        Array<Guid> roots(allocator);
        if (auto checked =
                SystemCookCheckEmitters(registry, access, asset, allocator, check, roots);
            !checked) {
            compiled = SystemCookFail(context, AssetDiagnosticCode::None, checked.Error());
        } else if (check.error == ErrorCode::OutOfMemory) {
            compiled = SystemCookFail(context, AssetDiagnosticCode::None, check.error);
        } else if (check.error != ErrorCode::None) {
            compiled = SystemCookFail(context, AssetDiagnosticCode::MissingDependency, check.error,
                                      0, check.related);
        } else {
            // 4–6) 해석기 미리 열기·요청·컴파일·메시지.
            compiled = SystemCookCompile(context, allocator, types, asset, roots.View(), format,
                                         versions, collections);
        }
    }

    auto unregistered = catalog.Unregister(types);
    if (!compiled) {
        return compiled;
    }

    if (!unregistered) {
        return SystemCookFail(context, AssetDiagnosticCode::None, unregistered.Error());
    }

    return Result<void>::Success();
}

#endif

} // namespace

Result<void> PlumeSystemCookProcessor::Compile(CookContext& context,
                                               Array<uint8>& format) const noexcept {
#if ROCKS_WITH_EDITOR_DATA
    if (context.allocator == nullptr || context.registry == nullptr) {
        return SystemCookFail(context, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    ObjectHandle asset;
    Array<PlumeCookResolvedVersion> versions(*context.allocator);
    PlumeCookCollectionUse collections(*context.allocator);
    format.Clear();
    return SystemCookCompileAsset(context, *allocator_, asset, format, versions, collections);
#else
    (void)format;
    return SystemCookFail(context, AssetDiagnosticCode::None, ErrorCode::Unsupported);
#endif
}

Result<void> PlumeSystemCookProcessor::Cook(CookContext& context) const noexcept {
#if ROCKS_WITH_EDITOR_DATA
    Allocator& allocator = *context.allocator;
    ObjectRegistry& registry = *context.registry;
    const ObjectAccessContext& access = context.access;
    if (context.bulkSource == nullptr) {
        return SystemCookFail(context, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    // 1–6) 대표 에셋 확인과 컴파일.
    ObjectHandle system;
    Array<uint8> format(allocator);
    Array<PlumeCookResolvedVersion> versions(allocator);
    PlumeCookCollectionUse collections(allocator);
    if (auto compiled =
            SystemCookCompileAsset(context, *allocator_, system, format, versions, collections);
        !compiled) {
        return compiled;
    }

    // 7) 컴파일 결과 기록과 렌더러 쿠킹 제외 판정(10.19.4절 — 저장 칸과 컴파일 값 확인). 칸 빼기는
    // 포트 객체 사본 뒤에 한다(렌더러 정보 포트가 고른 판 안 렌더러를 본다).
    PlumeCompiledSystemData compiledData;
    if (auto read = ReadPlumeCompiledSystemData(format.View(), compiledData); !read) {
        return SystemCookFail(context, AssetDiagnosticCode::None, read.Error());
    }

    PlumeSystemRendererExclusion exclusion(allocator);
    if (auto planned = exclusion.Plan(context, system, compiledData); !planned) {
        return planned;
    }

    // 8) 포트 객체 사본(시스템 하위 객체)과 기본값 표·User 포트 매개변수 검사(9.9.6절 — 교환 앞).
    // 사본은 이 함수의 모든 반환 길에서 Discard한다.
    PlumePortObjects portObjects(allocator);
    {
        const SystemCookOwners owners(registry, access, system, versions.View(),
                                      collections.ports.View());
        if (auto made =
                PlumeMakePortObjects(registry, access, compiledData, owners, system, portObjects);
            !made) {
            return SystemCookFail(context, AssetDiagnosticCode::None, made.Error());
        }
    }

    if (auto checked = SystemCookPortIssues(context, system, portObjects); !checked) {
        SystemCookDiscardPorts(registry, access, portObjects);
        return checked;
    }

    Array<ObjectHandle> userPorts(allocator);
    if (auto checked = SystemCookCheckUserPorts(context, system, compiledData, userPorts);
        !checked) {
        SystemCookDiscardPorts(registry, access, portObjects);
        return checked;
    }

    // 컬렉션 포트 객체 검사와 parameterCollections 값(12.11.6절·12.11.9절).
    if (auto checked =
            SystemCookCheckCollectionPorts(context, compiledData, collections.ports.View());
        !checked) {
        SystemCookDiscardPorts(registry, access, portObjects);
        return checked;
    }

    Array<ObjectHandle> heldCollections(allocator);
    if (auto made = SystemCookCollectionObjects(context, compiledData, collections.assets.View(),
                                                heldCollections);
        !made) {
        SystemCookDiscardPorts(registry, access, portObjects);
        return made;
    }

    if (auto checked = SystemCookCheckCollectionOverrides(context, system, compiledData);
        !checked) {
        SystemCookDiscardPorts(registry, access, portObjects);
        return checked;
    }

    Array<ObjectHandle> heldPorts(allocator);
    for (const RootRef<PlumeDataPort>& object : portObjects.objects) {
        if (auto pushed = heldPorts.TryPushBack(object.Handle()); !pushed) {
            SystemCookDiscardPorts(registry, access, portObjects);
            return SystemCookFail(context, AssetDiagnosticCode::None, pushed.Error());
        }
    }

    // 근원 포트 사본과 User 포트 객체의 로드 의존이다(9.20.4절 — Hard 의존 portLoadDependencies).
    Array<ObjectHandle> heldLoads(allocator);
    if (auto collected =
            SystemCookLoadDependencies(context, allocator, heldPorts.View(), heldLoads);
        !collected) {
        SystemCookDiscardPorts(registry, access, portObjects);
        return collected;
    }

    if (auto collected =
            SystemCookLoadDependencies(context, allocator, userPorts.View(), heldLoads);
        !collected) {
        SystemCookDiscardPorts(registry, access, portObjects);
        return collected;
    }

    // 포트 쿠킹 검사(12.15.9절)는 로드 의존을 연 뒤에 돈다(검사가 연 채널 자산을 읽는다).
    {
        const SystemCookOwners owners(registry, access, system, versions.View(),
                                      collections.ports.View());
        if (auto checked =
                SystemCookRunPortChecks(context, allocator, owners, compiledData, portObjects,
                                        userPorts.View(), collections.ports.View());
            !checked) {
            SystemCookDiscardPorts(registry, access, portObjects);
            return checked;
        }
    }

    // 저장 태그 자기 확인에 줄 쿠킹 로드 의존의 사본이다(교환 뒤 heldLoads는 편집 값을 쥔다).
    Array<ObjectHandle> cookedLoads(allocator);
    for (const ObjectHandle load : heldLoads) {
        if (auto pushed = cookedLoads.TryPushBack(load); !pushed) {
            SystemCookDiscardPorts(registry, access, portObjects);
            return SystemCookFail(context, AssetDiagnosticCode::None, pushed.Error());
        }
    }

    // 남은 Sprite 렌더러의 static bool 머티리얼(10.19.5절 — 파생 instance를 연다). 칸을 빼기 전에
    // 모아 진단의 렌더러 번호가 편집 목록 번호다. 교환은 다른 교환 뒤에 하고 가장 먼저 되돌린다
    // (실패 길은 소멸자가 되돌린다).
    PlumeStaticSwitchCook switches(allocator);
    if (auto collected = switches.Collect(context, system, compiledData, exclusion.Excluded());
        !collected) {
        SystemCookDiscardPorts(registry, access, portObjects);
        return collected;
    }

    // 9) 빠지는 렌더러 칸을 이미터 사본 목록에서 빼고(실패 길은 소멸자가 되돌린다), 남은 렌더러만
    // cutout 굽기(10.13.4절 — 시스템 패키지 하위 객체, 실패 진단은 공용 단계가 채운다)와 Mesh LOD
    // 값(10.17.2절 — 컴파일 결과의 static 변수 기록)을 모은다.
    if (auto removed = exclusion.Remove(context); !removed) {
        SystemCookDiscardPorts(registry, access, portObjects);
        return removed;
    }

    PlumeCutoutCook cutouts(allocator);
    if (auto collected = SystemCookCollectCutouts(context, system, cutouts); !collected) {
        SystemCookDiscardPorts(registry, access, portObjects);
        return collected;
    }

    if (auto baked = cutouts.Bake(context); !baked) {
        SystemCookDiscardPorts(registry, access, portObjects);
        return baked;
    }

    PlumeMeshLodCook lods(allocator);
    if (auto collected = SystemCookCollectLods(context, system, compiledData, lods); !collected) {
        SystemCookDiscardPorts(registry, access, portObjects);
        return collected;
    }

    // 10) 형식 byte·cutout·LOD 값·portObjects를 교환해 쓰고, 성공·실패 모두 역순으로 다시 교환한다.
    CookChainedBulkSource bulk(allocator, context.bulkSource);
    auto added = bulk.Add(format.View());
    if (!added) {
        SystemCookDiscardPorts(registry, access, portObjects);
        return SystemCookFail(context, AssetDiagnosticCode::None, added.Error());
    }

    BulkDataRef held = added.Value();
    if (auto swapped = SwapSystemCompiled(registry, access, system, held); !swapped) {
        SystemCookDiscardPorts(registry, access, portObjects);
        return SystemCookFail(context, AssetDiagnosticCode::None, swapped.Error());
    }

    if (auto exchanged = cutouts.Exchange(context); !exchanged) {
        (void)SwapSystemCompiled(registry, access, system, held);
        SystemCookDiscardPorts(registry, access, portObjects);
        return exchanged;
    }

    if (auto exchanged = lods.Exchange(context); !exchanged) {
        (void)cutouts.Restore(context);
        (void)SwapSystemCompiled(registry, access, system, held);
        SystemCookDiscardPorts(registry, access, portObjects);
        return exchanged;
    }

    if (auto exchanged = SwapSystemPortObjects(registry, access, system, heldPorts); !exchanged) {
        (void)lods.Restore(context);
        (void)cutouts.Restore(context);
        (void)SwapSystemCompiled(registry, access, system, held);
        SystemCookDiscardPorts(registry, access, portObjects);
        return SystemCookFail(context, AssetDiagnosticCode::None, exchanged.Error());
    }

    if (auto exchanged = SwapSystemLoadDependencies(registry, access, system, heldLoads);
        !exchanged) {
        auto portsRestored = SwapSystemPortObjects(registry, access, system, heldPorts);
        (void)lods.Restore(context);
        (void)cutouts.Restore(context);
        (void)SwapSystemCompiled(registry, access, system, held);
        SystemCookReleasePorts(registry, access, system, portsRestored.IsOk(), portObjects);
        return SystemCookFail(context, AssetDiagnosticCode::None, exchanged.Error());
    }

    if (auto exchanged = switches.Exchange(context); !exchanged) {
        auto loadsRestored = SwapSystemLoadDependencies(registry, access, system, heldLoads);
        auto portsRestored = SwapSystemPortObjects(registry, access, system, heldPorts);
        (void)loadsRestored;
        (void)lods.Restore(context);
        (void)cutouts.Restore(context);
        (void)SwapSystemCompiled(registry, access, system, held);
        SystemCookReleasePorts(registry, access, system, portsRestored.IsOk(), portObjects);
        return exchanged;
    }

    if (auto exchanged = SwapSystemCollections(registry, access, system, heldCollections);
        !exchanged) {
        auto switchesRestored = switches.Restore(context);
        auto loadsRestored = SwapSystemLoadDependencies(registry, access, system, heldLoads);
        auto portsRestored = SwapSystemPortObjects(registry, access, system, heldPorts);
        (void)switchesRestored;
        (void)loadsRestored;
        (void)lods.Restore(context);
        (void)cutouts.Restore(context);
        (void)SwapSystemCompiled(registry, access, system, held);
        SystemCookReleasePorts(registry, access, system, portsRestored.IsOk(), portObjects);
        return SystemCookFail(context, AssetDiagnosticCode::None, exchanged.Error());
    }

    CookContext write = context;
    write.bulkSource = &bulk;
    write.excludedObjects = exclusion.Excluded();
    // 저장 태그 자기 확인은 모든 교환 뒤에 한다(포트 로드 의존까지 쓰기와 같은 Hard 의존을 본다).
    Result<void> cooked = exclusion.CheckTags(context, cookedLoads.View());
    if (cooked) {
        cooked = WriteCookedPackage(write, 0);
    }

    if (cooked && write.excludedReferences != 0) {
        Log::Warning(LogPlumeCook,
                     "Plume system cook of {Asset}: {Count} references to renderers that are not "
                     "cooked were written as null",
                     SystemCookAsset(context), write.excludedReferences);
        if (auto warned =
                SystemCookWarn(context, AssetDiagnosticCode::PlumeRendererExcludedReferences,
                               write.excludedReferences);
            !warned) {
            cooked = SystemCookFail(context, AssetDiagnosticCode::None, warned.Error());
        }
    }

    // 역순으로 모두 되돌린 뒤 사본을 놓는다. 되돌리기 실패는 에디터 객체에 쿠킹 값이 남은 것이라
    // 쓰기 오류보다 먼저 알린다.
    auto collectionsRestored = SwapSystemCollections(registry, access, system, heldCollections);
    auto switchesRestored = switches.Restore(context);
    auto loadsRestored = SwapSystemLoadDependencies(registry, access, system, heldLoads);
    auto portsRestored = SwapSystemPortObjects(registry, access, system, heldPorts);
    auto lodsRestored = lods.Restore(context);
    auto cutoutsRestored = cutouts.Restore(context);
    auto compiledRestored = SwapSystemCompiled(registry, access, system, held);
    auto renderersRestored = exclusion.Restore(context);
    SystemCookReleasePorts(registry, access, system, portsRestored.IsOk(), portObjects);
    if (!renderersRestored) {
        return renderersRestored;
    }

    if (!switchesRestored) {
        return switchesRestored;
    }

    if (!compiledRestored) {
        return SystemCookFail(context, AssetDiagnosticCode::None, compiledRestored.Error());
    }

    if (!collectionsRestored) {
        return SystemCookFail(context, AssetDiagnosticCode::None, collectionsRestored.Error());
    }

    if (!portsRestored) {
        return SystemCookFail(context, AssetDiagnosticCode::None, portsRestored.Error());
    }

    if (!loadsRestored) {
        return SystemCookFail(context, AssetDiagnosticCode::None, loadsRestored.Error());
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
