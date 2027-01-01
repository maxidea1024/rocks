#include <Base/Compiler.h>
#include <Base/InitializerList.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectRegistry.h>
#include <Plume/PlumeCompiledPortData.h>
#include <Plume/PlumeDataPort.generated.h>
#include <Plume/PlumeEmitterVersion.generated.h>
#include <Plume/PlumePortAttributeReads.h>
#include <Plume/PlumeScriptVersion.generated.h>
#include <Plume/PlumeSystem.generated.h>
#include <Plume/PlumeTypeClass.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeCook/PlumeCollectPortEmitterDependencies.h>

#include "PlumeCookLog.h"

// 포트 이미터 의존 모으기다(Docs/Design/Plume/09-DataPorts/09.10-Pu8dPortRuntime.ko.md 9.10.8절).
namespace rocks {

namespace plume_collect_port_emitter_dependencies {

namespace {

#if ROCKS_WITH_EDITOR_DATA

Result<void> CollectFail(ErrorCode error, const char* cause) noexcept {
    Log::Error(LogPlumeCook, "Plume port emitter dependencies failed: {Cause} ({Error})", cause,
               ErrorCodeName(error));
    return Result<void>::Failure(error);
}

Result<ObjectHandle> HandleFail(ErrorCode error, const char* cause) noexcept {
    (void)CollectFail(error, cause);
    return Result<ObjectHandle>::Failure(error);
}

// 그래프 주인 owner(T)의 portDefaults에서 node의 첫 원소 객체다(없으면 빈 handle).
template <class T>
Result<ObjectHandle> DefaultPort(ObjectRegistry& registry, const ObjectAccessContext& access,
                                 ObjectHandle owner, Guid node) noexcept {
    auto borrowed = registry.Resolve<T>(access, owner);
    if (!borrowed) {
        return HandleFail(borrowed.Error(), "a graph owner could not be borrowed");
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return HandleFail(value.Error(), "a graph owner could not be read");
    }

    const auto& defaults = value.Value()->portDefaults;
    for (usize index = 0; index < defaults.Size(); ++index) {
        const PlumeGraphPortDefault& entry = defaults[index];
        if (entry.node == node) {
            return Result<ObjectHandle>::Success(entry.port.Handle());
        }
    }

    return Result<ObjectHandle>::Success(ObjectHandle{});
}

// Object 근원의 원본 포트 객체다(origin 원소 주인의 기본값 — 사본 아님).
Result<ObjectHandle> ObjectSourcePort(ObjectRegistry& registry, const ObjectAccessContext& access,
                                      const PlumeCompiledSystemData& compiled,
                                      const PlumePortOwnerLookup& lookup,
                                      const PlumeCompiledPortSourceData& source) noexcept {
    const PlumeCompiledScriptData* script = PlumeCompiledScriptAt(compiled, source.script);
    if (script == nullptr || source.element < 0 ||
        static_cast<usize>(source.element) >= script->ports.Size()) {
        return HandleFail(ErrorCode::InvalidArgument, "a port source origin is out of range");
    }

    const PlumeCompiledPortData& origin = script->ports[static_cast<usize>(source.element)];
    switch (origin.owner) {
    case PlumePortOwnerKind::System: {
        auto system = lookup.FindSystem();
        if (!system) {
            return HandleFail(system.Error(), "the system could not be found");
        }

        return DefaultPort<PlumeSystem>(registry, access, system.Value(), origin.node);
    }
    case PlumePortOwnerKind::Emitter: {
        auto emitter = lookup.FindEmitter(origin.emitter);
        if (!emitter) {
            return HandleFail(emitter.Error(), "an emitter version could not be found");
        }

        return DefaultPort<PlumeEmitterVersion>(registry, access, emitter.Value(), origin.node);
    }
    case PlumePortOwnerKind::Script: {
        auto found = lookup.FindScript(origin.script, origin.scriptVersion);
        if (!found) {
            return HandleFail(found.Error(), "a script version could not be found");
        }

        return DefaultPort<PlumeScriptVersion>(registry, access, found.Value(), origin.node);
    }
    default:
        return HandleFail(ErrorCode::InvalidArgument, "a port source origin has no graph owner");
    }
}

// User 근원의 시스템 기본 객체다(같은 이름 DataPort User 매개변수 — 없으면 빈 handle).
Result<ObjectHandle> UserSourcePort(ObjectRegistry& registry, const ObjectAccessContext& access,
                                    const PlumePortOwnerLookup& lookup,
                                    const PlumeCompiledPortSourceData& source) noexcept {
    NamePool* names = registry.Names();
    if (names == nullptr) {
        return HandleFail(ErrorCode::Unsupported, "the registry has no name pool");
    }

    auto handle = lookup.FindSystem();
    if (!handle) {
        return HandleFail(handle.Error(), "the system could not be found");
    }

    auto borrowed = registry.Resolve<PlumeSystem>(access, handle.Value());
    if (!borrowed) {
        return HandleFail(borrowed.Error(), "the system could not be borrowed");
    }

    auto system = borrowed.Value().Get();
    if (!system) {
        return HandleFail(system.Error(), "the system could not be read");
    }

    // 객체 원소는 Object·DataPort User 매개변수 차례다(userParameterObjects).
    usize nextObject = 0;
    for (const PlumeStoredParameter& stored : system.Value()->userParameters) {
        auto typeText = names->Acquire(stored.type);
        if (!typeText) {
            return HandleFail(typeText.Error(), "a user parameter type could not be read");
        }

        auto type = PlumeTypeRegistry::Find(typeText.Value().View());
        const PlumeTypeLayout* layout = type ? PlumeTypeRegistry::Layout(type.Value()) : nullptr;
        if (layout == nullptr || (layout->typeClass != PlumeTypeClass::Object &&
                                  layout->typeClass != PlumeTypeClass::DataPort)) {
            continue;
        }

        auto nameText = names->Acquire(stored.name);
        if (!nameText) {
            return HandleFail(nameText.Error(), "a user parameter name could not be read");
        }

        if (layout->typeClass == PlumeTypeClass::DataPort &&
            EqualsIgnoringAsciiCase(nameText.Value().View(), source.name.View())) {
            return Result<ObjectHandle>::Success(
                nextObject < system.Value()->userParameterObjects.Size()
                    ? system.Value()->userParameterObjects[nextObject]
                    : ObjectHandle{});
        }

        ++nextObject;
    }

    return Result<ObjectHandle>::Success(ObjectHandle{});
}

// 포트 객체 port의 의존 이름을 names 뒤에, 속성 읽기를 reads에 더한다(빈 handle·포트가 아닌
// class는 의존·읽기 없음).
Result<void> PortNames(ObjectRegistry& registry, const ObjectAccessContext& access,
                       ObjectHandle port, Array<String>& names,
                       PlumePortAttributeReads& reads) noexcept {
    if (port.IsNull()) {
        return Result<void>::Success();
    }

    auto borrowed = registry.Resolve<PlumeDataPort>(access, port);
    if (!borrowed) {
        // class가 다른 객체는 쿠킹의 기본값·User 포트 검사가 Error로 알린다.
        if (borrowed.Error() == ErrorCode::TypeMismatch) {
            return Result<void>::Success();
        }

        return CollectFail(borrowed.Error(), "a port object could not be borrowed");
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return CollectFail(value.Error(), "a port object could not be read");
    }

    if (auto listed = value.Value()->EmitterDependencies(names); !listed) {
        return CollectFail(listed.Error(), "a port object did not list its emitter dependencies");
    }

    if (auto listed = value.Value()->ReadsEmitterAttributes(reads); !listed) {
        return CollectFail(listed.Error(), "a port object did not list its attribute reads");
    }

    return Result<void>::Success();
}

// 근원마다 물은 값이다(처음 물을 때 한 번 모은다).
struct SourceAnswers {
    explicit SourceAnswers(Allocator& allocator) noexcept
        : names(allocator), reads(allocator), queried(allocator) {
    }

    Array<Array<String>> names;
    Array<PlumePortAttributeReads> reads;
    Array<bool> queried;
};

// 근원 source의 의존 이름과 속성 읽기다(처음 물을 때 한 번 모은다).
Result<void> SourceNames(ObjectRegistry& registry, const ObjectAccessContext& access,
                         const PlumeCompiledSystemData& compiled,
                         const PlumePortOwnerLookup& lookup, usize source,
                         SourceAnswers& answers) noexcept {
    Array<bool>& queried = answers.queried;
    if (queried[source]) {
        return Result<void>::Success();
    }

    const PlumeCompiledPortSourceData& entry = compiled.portSources[source];
    Result<ObjectHandle> port = Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
    switch (entry.kind) {
    case PlumePortSourceKind::User:
        port = UserSourcePort(registry, access, lookup, entry);
        break;
    case PlumePortSourceKind::Object:
        port = ObjectSourcePort(registry, access, compiled, lookup, entry);
        break;
    case PlumePortSourceKind::Collection:
        // 컬렉션 포트 객체는 쿠킹 찾기가 준다(12.11.6절 — override 우선).
        port = lookup.FindCollectionPortObject(entry.name.View());
        if (!port) {
            return CollectFail(port.Error(), "a collection port object could not be found");
        }

        if (port.Value().IsNull()) {
            return CollectFail(ErrorCode::NotFound, "a collection port object is empty");
        }

        break;
    default:
        return CollectFail(ErrorCode::CorruptData, "a port source kind is unknown");
    }

    if (!port) {
        return Result<void>::Failure(port.Error());
    }

    if (auto listed =
            PortNames(registry, access, port.Value(), answers.names[source], answers.reads[source]);
        !listed) {
        return listed;
    }

    queried[source] = true;
    return Result<void>::Success();
}

// script의 포트 원소가 쓰는 근원을 used에 표시한다.
Result<void> MarkSources(const PlumeCompiledScriptData& script, Array<bool>& used) noexcept {
    for (const PlumeCompiledPortData& port : script.ports) {
        if (port.source >= used.Size()) {
            return CollectFail(ErrorCode::InvalidArgument, "a port element source is out of range");
        }

        used[port.source] = true;
    }

    return Result<void>::Success();
}

// 이름이 name인 slot 번호다(없으면 −1).
int32 SlotNamed(const PlumeCompiledSystemData& compiled, StringView name) noexcept {
    for (usize slot = 0; slot < compiled.emitters.Size(); ++slot) {
        if (EqualsIgnoringAsciiCase(compiled.emitters[slot].name.View(), name)) {
            return static_cast<int32>(slot);
        }
    }

    return -1;
}

// 이미터 slot의 의존 이름 하나를 더한다(자기 제외·id 중복 제외, 없는 이름은 이미터마다 한 번).
Result<void> AddDependency(const PlumeCompiledSystemData& compiled, int32 emitter, StringView name,
                           Array<Guid>& ids, Array<PlumePortMissingEmitter>& missing) noexcept {
    const int32 slot = SlotNamed(compiled, name);
    if (slot == emitter) {
        return Result<void>::Success();
    }

    if (slot >= 0) {
        const Guid id = compiled.emitters[static_cast<usize>(slot)].id;
        if (ids.Contains(id)) {
            return Result<void>::Success();
        }

        if (auto pushed = ids.TryPushBack(id); !pushed) {
            return CollectFail(pushed.Error(), "the emitter dependencies could not grow");
        }

        return Result<void>::Success();
    }

    for (const PlumePortMissingEmitter& entry : missing) {
        if (entry.emitter == emitter && EqualsIgnoringAsciiCase(entry.dependency.View(), name)) {
            return Result<void>::Success();
        }
    }

    auto added = missing.TryEmplaceBack(missing.GetAllocator());
    if (!added) {
        return CollectFail(added.Error(), "the missing emitter list could not grow");
    }

    added.Value()->emitter = emitter;
    if (auto assigned = added.Value()->dependency.TryAssign(name); !assigned) {
        return CollectFail(assigned.Error(), "a missing emitter name could not be copied");
    }

    return Result<void>::Success();
}

// script의 포트 원소마다 근원의 속성 읽기를 reads에 표시한다(9.16.6절). user는 원소를 쓰는
// 이미터 slot이다(−1이면 원소 sourceEmitter로 찾는다 — 시스템 스크립트).
Result<void> MarkAttributeReads(ObjectRegistry& registry, const ObjectAccessContext& access,
                                const PlumeCompiledSystemData& compiled,
                                const PlumePortOwnerLookup& lookup,
                                const PlumeCompiledScriptData& script, int32 user,
                                SourceAnswers& answers, Array<bool>& reads) noexcept {
    for (const PlumeCompiledPortData& port : script.ports) {
        if (port.source >= answers.queried.Size()) {
            return CollectFail(ErrorCode::InvalidArgument, "a port element source is out of range");
        }

        if (auto listed = SourceNames(registry, access, compiled, lookup, port.source, answers);
            !listed) {
            return listed;
        }

        const PlumePortAttributeReads& read = answers.reads[port.source];
        const int32 owner = user >= 0 ? user
                                      : (port.sourceEmitter.IsEmpty()
                                             ? -1
                                             : SlotNamed(compiled, port.sourceEmitter.View()));
        // 꺼진 이미터는 컴파일하지 않으므로(다듬을 layout이 없다) 표시하지 않는다. 표시하면
        // 쓸모없는 두 번째 컴파일만 돈다.
        if (read.owner && owner >= 0 && compiled.emitters[static_cast<usize>(owner)].enabled) {
            reads[static_cast<usize>(owner)] = true;
        }

        for (const String& name : read.emitters) {
            const int32 slot = SlotNamed(compiled, name.View());
            if (slot >= 0 && compiled.emitters[static_cast<usize>(slot)].enabled) {
                reads[static_cast<usize>(slot)] = true;
            }
        }
    }

    return Result<void>::Success();
}

#endif

} // namespace

} // namespace plume_collect_port_emitter_dependencies

Result<void> PlumeCollectPortEmitterDependencies(ObjectRegistry& registry,
                                                 const ObjectAccessContext& access,
                                                 const PlumeCompiledSystemData& compiled,
                                                 const PlumePortOwnerLookup& owners,
                                                 PlumePortEmitterDependencies& out) noexcept {
    out.emitters.Clear();
    out.missing.Clear();
    out.attributeReads.Clear();
#if ROCKS_WITH_EDITOR_DATA
    using namespace plume_collect_port_emitter_dependencies;
    Allocator& allocator = out.missing.GetAllocator();
    auto fail = [&](Result<void> failed) noexcept {
        out.emitters.Clear();
        out.missing.Clear();
        out.attributeReads.Clear();
        return failed;
    };

    const usize sourceCount = compiled.portSources.Size();
    SourceAnswers answers(allocator);
    Array<bool> used(allocator);
    if (!answers.names.TryReserve(sourceCount) || !answers.reads.TryReserve(sourceCount) ||
        !answers.queried.TryResize(sourceCount) || !used.TryResize(sourceCount) ||
        !out.attributeReads.TryResize(compiled.emitters.Size())) {
        return fail(CollectFail(ErrorCode::OutOfMemory, "the source tables could not grow"));
    }

    for (usize source = 0; source < sourceCount; ++source) {
        if (!answers.names.TryEmplaceBack(allocator) || !answers.reads.TryEmplaceBack(allocator)) {
            return fail(CollectFail(ErrorCode::OutOfMemory, "the source tables could not grow"));
        }
    }

    for (usize slot = 0; slot < compiled.emitters.Size(); ++slot) {
        auto added = out.emitters.TryEmplaceBack(allocator);
        if (!added) {
            return fail(CollectFail(ErrorCode::OutOfMemory, "the emitter list could not grow"));
        }

        const PlumeCompiledEmitterData& emitter = compiled.emitters[slot];
        if (!emitter.enabled) {
            continue;
        }

        for (usize source = 0; source < sourceCount; ++source) {
            used[source] = false;
        }

        if (auto marked = MarkSources(emitter.particleSpawn, used); !marked) {
            return fail(Move(marked));
        }

        if (auto marked = MarkSources(emitter.particleUpdate, used); !marked) {
            return fail(Move(marked));
        }

        // GPU 이미터의 단계 스크립트도 본다(UE는 GPU 이미터의 합본 계산 스크립트 — 단계 포함 —
        // 에서 찾음, NiagaraSystem.cpp:2329).
        for (const PlumeCompiledScriptData& stage : emitter.simStageScripts) {
            if (auto marked = MarkSources(stage, used); !marked) {
                return fail(Move(marked));
            }
        }

        for (usize source = 0; source < sourceCount; ++source) {
            if (!used[source]) {
                continue;
            }

            if (auto listed = SourceNames(registry, access, compiled, owners, source, answers);
                !listed) {
                return fail(Move(listed));
            }

            for (const String& name : answers.names[source]) {
                if (auto dependency = AddDependency(compiled, static_cast<int32>(slot), name.View(),
                                                    out.emitters[slot], out.missing);
                    !dependency) {
                    return fail(Move(dependency));
                }
            }
        }
    }

    // 속성 읽기는 모든 스크립트의 원소를 본다(UE는 이미터 그래프만 본다 — PUD321).
    for (const PlumeCompiledScriptData* system : {&compiled.systemSpawn, &compiled.systemUpdate}) {
        if (auto marked = MarkAttributeReads(registry, access, compiled, owners, *system, -1,
                                             answers, out.attributeReads);
            !marked) {
            return fail(Move(marked));
        }
    }

    for (usize slot = 0; slot < compiled.emitters.Size(); ++slot) {
        const PlumeCompiledEmitterData& emitter = compiled.emitters[slot];
        if (!emitter.enabled) {
            continue;
        }

        const int32 user = static_cast<int32>(slot);
        for (const PlumeCompiledScriptData* particles :
             {&emitter.particleSpawn, &emitter.particleUpdate}) {
            if (auto marked = MarkAttributeReads(registry, access, compiled, owners, *particles,
                                                 user, answers, out.attributeReads);
                !marked) {
                return fail(Move(marked));
            }
        }

        for (const PlumeCompiledScriptData& handler : emitter.eventHandlerScripts) {
            if (auto marked = MarkAttributeReads(registry, access, compiled, owners, handler, user,
                                                 answers, out.attributeReads);
                !marked) {
                return fail(Move(marked));
            }
        }

        for (const PlumeCompiledScriptData& stage : emitter.simStageScripts) {
            if (auto marked = MarkAttributeReads(registry, access, compiled, owners, stage, user,
                                                 answers, out.attributeReads);
                !marked) {
                return fail(Move(marked));
            }
        }
    }

    return Result<void>::Success();
#else
    (void)registry;
    (void)access;
    (void)compiled;
    (void)owners;
    return Result<void>::Failure(ErrorCode::Unsupported);
#endif
}

} // namespace rocks
