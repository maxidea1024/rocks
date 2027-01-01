#include <Base/Compiler.h>
#include <PlumeCompiler/PlumeSystemAssetRequest.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlumeCompilerAllocator.h"
#include "PlumeCompilerLog.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Platform/Memory.h>
#include <Plume/PlumeEmitter.generated.h>
#include <Plume/PlumeEmitterSlot.h>
#include <Plume/PlumeEmitterVersion.generated.h>
#include <Plume/PlumeRendererBindingContext.h>
#include <Plume/PlumeRendererProperties.generated.h>
#include <Plume/PlumeScript.generated.h>
#include <Plume/PlumeSystem.generated.h>
#include <Plume/PlumeTypeLayout.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeSchema/PlumeNodeKind.h>
#include <PlumeSchema/PlumePortCalls.h>
#include <PlumeSchema/PlumeOutputNodeProperties.generated.h>

namespace rocks {

namespace {

// 렌더러가 묶은 이름 가운데 입자 속성의 머리다(10.12.4절 — 입자로 풀린 이름만 다듬기 씨앗).
constexpr StringView AssetRequestParticlesPrefix = "Particles.";

// static 값 byte 수(int32 하나)와 position 저장·실행 byte 수다(5.8.1절).
constexpr usize AssetRequestStaticBytes = sizeof(int32);
constexpr usize AssetRequestPositionComponents = 3;
constexpr usize AssetRequestStoredPositionBytes = AssetRequestPositionComponents * sizeof(double);

// 자산 객체를 Borrow로 쥔다. 할당 실패는 그대로, 그 밖(없음·다른 타입·수명)은 NotFound와 Error
// 로그다.
template <class T>
Result<T*> AssetRequestResolve(ObjectRegistry& objects, ObjectHandle handle, StringView what,
                               Borrow<T>& out) noexcept {
    auto borrow = objects.Resolve<T>(objects.OwnerAccess(), handle);
    Result<T*> pointer = borrow ? borrow.Value().Get() : Result<T*>::Failure(borrow.Error());
    if (pointer && pointer.Value() != nullptr) {
        out = Move(borrow.Value());
        return pointer;
    }

    const ErrorCode error = pointer ? ErrorCode::NotFound : pointer.Error();
    if (error == ErrorCode::OutOfMemory) {
        return Result<T*>::Failure(error);
    }

    Log::Error(LogPlumeCompiler,
               "Plume system compile request was not built: the {What} could not be resolved "
               "({Error})",
               what, ErrorCodeName(error));
    return Result<T*>::Failure(ErrorCode::NotFound);
}

// 이름 글을 out 끝에 더한다.
Result<void> AssetRequestNameText(NamePool& names, Name name, Array<String>& out) noexcept {
    auto lease = names.Acquire(name);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    String text(detail::PlumeCompilerAllocator());
    if (!text.TryAppend(lease.Value().View()) || !out.TryPushBack(Move(text))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

// 저장 타입 이름의 타입이다. 모르면 NotFound와 Error 로그다.
Result<PlumeTypeId> AssetRequestType(NamePool& names, Name parameter, Name type) noexcept {
    auto typeLease = names.Acquire(type);
    if (!typeLease) {
        return Result<PlumeTypeId>::Failure(typeLease.Error());
    }

    auto found = PlumeTypeRegistry::Find(typeLease.Value().View());
    if (found) {
        return found;
    }

    auto nameLease = names.Acquire(parameter);
    Log::Error(LogPlumeCompiler,
               "Plume system compile request was not built: parameter {Name} has unknown type "
               "{Type}",
               nameLease ? nameLease.Value().View() : StringView(), typeLease.Value().View());
    return Result<PlumeTypeId>::Failure(ErrorCode::NotFound);
}

// 손상된 저장 값을 알린다.
Result<void> AssetRequestCorrupt(NamePool& names, Name parameter, StringView reason) noexcept {
    auto nameLease = names.Acquire(parameter);
    Log::Error(LogPlumeCompiler,
               "Plume system compile request was not built: stored value of {Name} is corrupt "
               "({Reason})",
               nameLease ? nameLease.Value().View() : StringView(), reason);
    return Result<void>::Failure(ErrorCode::CorruptData);
}

// 출력 노드 property를 읽지 못했다. 할당 실패는 그대로, 그 밖은 Error 로그와 CorruptData다(조용히
// 건너뛰면 원인 없는 OutputNodeMissing이 된다).
Result<Guid> AssetRequestOutputCorrupt(Guid node, ErrorCode error) noexcept {
    if (error == ErrorCode::OutOfMemory) {
        return Result<Guid>::Failure(error);
    }

    Log::Error(LogPlumeCompiler,
               "Plume system compile request was not built: output node {Node} properties could "
               "not be read ({Error})",
               node, ErrorCodeName(error));
    return Result<Guid>::Failure(ErrorCode::CorruptData);
}

// 문서 main graph에서 꺼지지 않은 Plume.Output 가운데 역할이 맞는 첫 노드다(UE FindOutputNode).
// stageId가 null이 아니면 stageId 속성도 같아야 한다(처리기 — UE FindEquivalentOutputNode의
// usageId 비교, 08.21.2절). 없으면 빈 id다.
Result<Guid> AssetRequestOutput(const nodegraph::GraphDocument& document,
                                const nodegraph::NodeTypeRegistry& registry, PlumeScriptRole role,
                                const Guid* stageId = nullptr) noexcept {
    auto outputType = registry.Names().TryFind(PlumeNodeTypeName(PlumeNodeKind::Output));
    const nodegraph::GraphReadView view(document, registry);
    const nodegraph::Graph* graph = view.FindGraph(document.mainGraph);
    if (!outputType || graph == nullptr) {
        return Result<Guid>::Success(Guid{});
    }

    for (const nodegraph::GraphNode& node : graph->nodes) {
        if (node.type != outputType.Value() ||
            node.enableState == nodegraph::NodeEnableState::Disabled) {
            continue;
        }

        auto reader = nodegraph::NodePropertyReader::Open(
            detail::PlumeCompilerAllocator(), node.properties.bytes.View(),
            GeneratedType<PlumeOutputNodeProperties>::Schema());
        if (!reader) {
            return AssetRequestOutputCorrupt(node.id, reader.Error());
        }

        auto read = reader.Value().ReadInteger("role", static_cast<int64>(PlumeScriptRole::Module));
        if (!read) {
            return AssetRequestOutputCorrupt(node.id, read.Error());
        }

        if (read.Value() != static_cast<int64>(role)) {
            continue;
        }

        if (stageId != nullptr) {
            auto stage = reader.Value().ReadGuid("stageId", Guid{});
            if (!stage) {
                return AssetRequestOutputCorrupt(node.id, stage.Error());
            }

            if (!(stage.Value() == *stageId)) {
                continue;
            }
        }

        return Result<Guid>::Success(node.id);
    }

    return Result<Guid>::Success(Guid{});
}

// 즉시 상수·static 값 모으기 상태다.
struct AssetRequestConstants {
    explicit AssetRequestConstants(Allocator& allocator) noexcept
        : seen(allocator), types(allocator) {
    }

    Array<Name> seen;
    Array<PlumeTypeId> types;
};

// 저장 매개변수 하나를 static 값 또는 즉시 상수 값으로 더한다.
Result<void> AssetRequestAddConstant(NamePool& names, const PlumeStoredParameter& parameter,
                                     AssetRequestConstants& state,
                                     PlumeSystemCompileInputs& out) noexcept {
    for (const Name seen : state.seen) {
        if (seen == parameter.name) {
            auto lease = names.Acquire(parameter.name);
            Log::Warning(LogPlumeCompiler,
                         "Plume live constant {Name} is stored more than once; the first value "
                         "is used",
                         lease ? lease.Value().View() : StringView());
            return Result<void>::Success();
        }
    }

    auto type = AssetRequestType(names, parameter.name, parameter.type);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    if (!state.seen.TryPushBack(parameter.name)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(type.Value());
    if (parameter.isStatic) {
        const bool int32Based = layout != nullptr && layout->int32Offsets.Size() == 1 &&
                                layout->floatOffsets.IsEmpty() && layout->halfOffsets.IsEmpty();
        if (!int32Based || parameter.value.Size() != AssetRequestStaticBytes) {
            return AssetRequestCorrupt(names, parameter.name,
                                       int32Based ? "static value is not 4 bytes"
                                                  : "static value type is not int32 based");
        }

        int32 value = 0;
        platform::MemoryCopy(&value, parameter.value.Data(), sizeof(value));
        if (type.Value() == PlumeTypes::Bool) {
            value = value != 0 ? 1 : 0;
        }

        return out.staticValues.TryPushBack(PlumeStaticValue{parameter.name, value})
                   ? Result<void>::Success()
                   : Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    Array<uint8> bytes(detail::PlumeCompilerAllocator());
    if (type.Value() == PlumeTypes::Position) {
        if (parameter.value.Size() != AssetRequestStoredPositionBytes) {
            return AssetRequestCorrupt(names, parameter.name, "position value is not 24 bytes");
        }

        if (!bytes.TryResize(AssetRequestPositionComponents * sizeof(float))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (usize component = 0; component < AssetRequestPositionComponents; ++component) {
            double stored = 0.0;
            platform::MemoryCopy(&stored, parameter.value.Data() + component * sizeof(double),
                                 sizeof(stored));
            const float value = static_cast<float>(stored);
            platform::MemoryCopy(bytes.Data() + component * sizeof(float), &value, sizeof(value));
        }
    } else if (!bytes.TryAppend(parameter.value.View())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (auto text = AssetRequestNameText(names, parameter.name, out.constantNames); !text) {
        return text;
    }

    if (!out.constantValues.TryPushBack(Move(bytes)) || !state.types.TryPushBack(type.Value())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

// 단계 스크립트 하나의 liveConstants를 모은다(빈 참조는 모을 것이 없다).
Result<void> AssetRequestAddScript(ObjectRegistry& objects, NamePool& names, ObjectHandle handle,
                                   AssetRequestConstants& state,
                                   PlumeSystemCompileInputs& out) noexcept {
    if (handle.IsNull()) {
        return Result<void>::Success();
    }

    Borrow<PlumeScript> borrow;
    auto script = AssetRequestResolve(objects, handle, "stage script", borrow);
    if (!script) {
        return Result<void>::Failure(script.Error());
    }

    const PlumeScript& value = *script.Value();
    if (!out.scriptObjects.TryPushBack(Move(borrow))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const PlumeStoredParameter& parameter : value.liveConstants) {
        if (auto added = AssetRequestAddConstant(names, parameter, state, out); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// slot의 이미터 버전을 찾는다(빈 Guid면 노출 버전).
Result<PlumeEmitterVersion*> AssetRequestVersion(ObjectRegistry& objects,
                                                 const PlumeEmitterSlot& slot,
                                                 PlumeSystemCompileInputs& out) noexcept {
    Borrow<PlumeEmitter> emitterBorrow;
    auto emitter =
        AssetRequestResolve(objects, slot.emitter.Handle(), "slot emitter", emitterBorrow);
    if (!emitter) {
        return Result<PlumeEmitterVersion*>::Failure(emitter.Error());
    }

    const PlumeEmitter& value = *emitter.Value();
    const Guid wanted = PlumeSlotEmitterVersionId(slot, value);
    for (usize index = 0; index < value.versions.Size(); ++index) {
        Borrow<PlumeEmitterVersion> versionBorrow;
        auto version =
            AssetRequestResolve(objects, value.versions[index], "emitter version", versionBorrow);
        if (!version) {
            return Result<PlumeEmitterVersion*>::Failure(version.Error());
        }

        if (version.Value()->version.id != wanted) {
            continue;
        }

        if (!out.emitterObjects.TryPushBack(Move(emitterBorrow)) ||
            !out.versionObjects.TryPushBack(Move(versionBorrow))) {
            return Result<PlumeEmitterVersion*>::Failure(ErrorCode::OutOfMemory);
        }

        return version;
    }

    Log::Error(LogPlumeCompiler,
               "Plume system compile request was not built: the emitter of a slot has no "
               "version {Version}",
               wanted);
    return Result<PlumeEmitterVersion*>::Failure(ErrorCode::NotFound);
}

// 이미터 버전의 처리기를 요청 꼴로 옮긴다. output은 stageId가 처리기 id인 ParticleEvent 출력
// 노드다(없으면 빈 id — 합성 검사가 OutputNodeMissing을 낸다).
Result<void> AssetRequestEventHandlers(const nodegraph::NodeTypeRegistry& registry,
                                       const PlumeEmitterVersion& version,
                                       Array<PlumeSystemCompileEventHandler>& out) noexcept {
    for (const PlumeEventHandler& handler : version.eventHandlers) {
        auto output = AssetRequestOutput(version.graph, registry, PlumeScriptRole::ParticleEvent,
                                         &handler.id);
        if (!output) {
            return Result<void>::Failure(output.Error());
        }

        PlumeSystemCompileEventHandler request;
        request.id = handler.id;
        request.output = output.Value();
        request.mode = handler.mode;
        request.updateInitialValues = handler.updateInitialValues;
        request.sourceEmitterId = handler.sourceEmitterId;
        request.sourceEventName = handler.sourceEventName;
        request.spawnNumber = handler.spawnNumber;
        request.maxEventsPerFrame = handler.maxEventsPerFrame;
        request.randomSpawnNumber = handler.randomSpawnNumber;
        request.minSpawnNumber = handler.minSpawnNumber;
        if (!out.TryPushBack(request)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

// 이미터 버전의 시뮬레이션 단계를 요청 꼴로 옮긴다(08.32.3절 — 꺼진 단계 포함). output은
// stageId가 단계 id인 ParticleSimulationStage 출력 노드다(없으면 빈 id — 검사가 OutputNodeMissing을
// 낸다).
Result<void> AssetRequestSimStages(const nodegraph::NodeTypeRegistry& registry,
                                   const PlumeEmitterVersion& version,
                                   Array<PlumeSystemCompileSimStage>& out) noexcept {
    for (const PlumeSimulationStage& stage : version.simStages) {
        auto output = AssetRequestOutput(version.graph, registry,
                                         PlumeScriptRole::ParticleSimulationStage, &stage.id);
        if (!output) {
            return Result<void>::Failure(output.Error());
        }

        PlumeSystemCompileSimStage request;
        request.output = output.Value();
        request.stage = &stage;
        if (!out.TryPushBack(request)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

// name을 겹침 없이 out에 더한다.
Result<void> AssetRequestAddUnique(Name name, Array<Name>& out) noexcept {
    for (const Name existing : out) {
        if (existing == name) {
            return Result<void>::Success();
        }
    }

    return out.TryPushBack(name);
}

// 이름 글을 Name으로 바꿔 겹침 없이 더한다. particlesOnly면 입자 속성 이름만 더한다.
Result<void> AssetRequestInternNames(NamePool& names, Span<const String> texts, bool particlesOnly,
                                     Array<Name>& out) noexcept {
    for (const String& text : texts) {
        if (particlesOnly && !text.View().StartsWith(AssetRequestParticlesPrefix)) {
            continue;
        }

        auto name = names.TryIntern(text.View());
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (auto added = AssetRequestAddUnique(name.Value(), out); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 이름 글 순(byte 순)으로 정렬한다(키·합성이 같은 순서를 보게).
Result<void> AssetRequestSortNames(NamePool& names, Array<Name>& out) noexcept {
    for (usize index = 1; index < out.Size(); ++index) {
        const Name key = out[index];
        auto keyLease = names.Acquire(key);
        if (!keyLease) {
            return Result<void>::Failure(keyLease.Error());
        }

        usize slot = index;
        while (slot > 0) {
            auto lease = names.Acquire(out[slot - 1]);
            if (!lease) {
                return Result<void>::Failure(lease.Error());
            }

            if (StringView::CompareBytes(lease.Value().View(), keyLease.Value().View()) <= 0) {
                break;
            }

            out[slot] = out[slot - 1];
            --slot;
        }

        out[slot] = key;
    }

    return Result<void>::Success();
}

// 이미터 버전 렌더러들의 binding 이름을 모은다(10.12.4절 — UE GetBoundAttributes·컴파일 Id
// AdditionalVariables). bound는 켜진 렌더러의 입자 속성 이름(겹침 없이 만난 순서), previous는 소스
// 모드 Particles인 렌더러(켜짐과 상관없이)의 이전 값 이름(겹침 없이 이름 순)이다.
Result<void> AssetRequestRendererNames(ObjectRegistry& objects, NamePool& names,
                                       const PlumeEmitterVersion& version, StringView emitterName,
                                       const PlumeRenderDefaults& defaults, Array<Name>& bound,
                                       Array<Name>& previous) noexcept {
    PlumeRendererBindingContext context;
    context.sourceEmitterName = emitterName;
    context.renderDefaults = defaults;
    for (usize index = 0; index < version.renderers.Size(); ++index) {
        Borrow<PlumeRendererProperties> borrow;
        auto renderer = AssetRequestResolve(objects, version.renderers[index], "renderer", borrow);
        if (!renderer) {
            return Result<void>::Failure(renderer.Error());
        }

        const PlumeRendererProperties& properties = *renderer.Value();
        Array<String> texts(detail::PlumeCompilerAllocator());
        if (properties.enabled) {
            if (auto collected = properties.CollectBoundAttributes(context, texts); !collected) {
                return collected;
            }

            if (auto added = AssetRequestInternNames(names, texts.View(), true, bound); !added) {
                return added;
            }
        }

        if (properties.SourceMode() != PlumeRendererSourceMode::Particles) {
            continue;
        }

        texts.Clear();
        if (auto collected = properties.CollectPreviousAttributes(context, texts); !collected) {
            return collected;
        }

        if (auto added = AssetRequestInternNames(names, texts.View(), true, previous); !added) {
            return added;
        }
    }

    return AssetRequestSortNames(names, previous);
}

// 이미터 버전 하나의 요청 원소다(이름은 뒤에 이름 글로 채운다).
Result<PlumeSystemCompileEmitter> AssetRequestEmitter(const nodegraph::NodeTypeRegistry& registry,
                                                      const PlumeEmitterSlot& slot,
                                                      const PlumeEmitterVersion& version) noexcept {
    using Out = Result<PlumeSystemCompileEmitter>;
    PlumeSystemCompileEmitter emitter;
    emitter.id = slot.id;
    emitter.enabled = slot.enabled;
    emitter.document = &version.graph;
    const PlumeScriptRole roles[] = {PlumeScriptRole::EmitterSpawn, PlumeScriptRole::EmitterUpdate,
                                     PlumeScriptRole::ParticleSpawn,
                                     PlumeScriptRole::ParticleUpdate};
    Guid* outputs[] = {&emitter.emitterSpawnOutput, &emitter.emitterUpdateOutput,
                       &emitter.particleSpawnOutput, &emitter.particleUpdateOutput};
    for (usize index = 0; index < sizeof(roles) / sizeof(roles[0]); ++index) {
        auto output = AssetRequestOutput(version.graph, registry, roles[index]);
        if (!output) {
            return Out::Failure(output.Error());
        }

        *outputs[index] = output.Value();
    }

    emitter.simTarget = version.simTarget;
    emitter.persistentIds = version.persistentIds;
    emitter.interpolatedSpawn = version.interpolatedSpawn;
    emitter.localSpace = version.localSpace;
    emitter.determinism = version.determinism;
    emitter.attributesToPreserve = version.attributesToPreserve.View();
    emitter.emitterDependencies = version.emitterDependencies.View();
    emitter.simStageLoops = version.simStageLoops.View();
    return Out::Success(emitter);
}

// graph의 포트 함수 호출 판을 올린 사본이 있으면 out.upgradedGraphs에 두고 graph가 그 사본을
// 가리키게 한다(9.7.4절 PUD405 — UE 로드 갱신, 자산은 그대로). 올릴 노드가 없으면 graph는 그대로다.
// NoUpgrade·Newer 노드는 사본에서도 그대로라 컴파일이 Error로 알린다.
Result<void> AssetRequestUpgrade(ObjectRegistry& objects, const nodegraph::GraphDocument*& graph,
                                 PlumeSystemCompileInputs& out) noexcept {
    Allocator& allocator = detail::PlumeCompilerAllocator();
    auto made = UniquePtr<nodegraph::GraphDocument>::TryMake(allocator, allocator);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    Array<PlumePortUpgradeEntry> entries(allocator);
    auto upgraded = PlumeUpgradePortCallsCopy(*graph, objects, allocator, *made.Value(), entries);
    if (!upgraded) {
        return Result<void>::Failure(upgraded.Error());
    }

    if (!upgraded.Value()) {
        return Result<void>::Success();
    }

    const nodegraph::GraphDocument* copy = made.Value().Get();
    if (auto pushed = out.upgradedGraphs.TryPushBack(Move(made.Value())); !pushed) {
        return pushed;
    }

    graph = copy;
    return Result<void>::Success();
}

Result<void> AssetRequestBuild(ObjectRegistry& objects, ObjectHandle systemHandle, bool forCook,
                               PlumeSystemCompileInputs& out) noexcept {
    const nodegraph::NodeTypeRegistry& registry = *out.registry;
    NamePool& names = registry.Names();
    auto system = AssetRequestResolve(objects, systemHandle, "system", out.system);
    if (!system) {
        return Result<void>::Failure(system.Error());
    }

    const PlumeSystem& value = *system.Value();
    out.systemGraph = &value.graph;
    auto spawn = AssetRequestOutput(value.graph, registry, PlumeScriptRole::SystemSpawn);
    if (!spawn) {
        return Result<void>::Failure(spawn.Error());
    }

    auto update = AssetRequestOutput(value.graph, registry, PlumeScriptRole::SystemUpdate);
    if (!update) {
        return Result<void>::Failure(update.Error());
    }

    out.spawnOutput = spawn.Value();
    out.updateOutput = update.Value();

    // 쿠킹 선택 실효 값(UE bBakeOutRapidIteration·bTrimAttributes 쌍).
    const PlumeCookOptions& cook = value.cookOptions;
    out.rapidIteration = forCook ? !cook.bakeLiveConstantsOnCook : !cook.bakeLiveConstants;
    out.trimAttributes = forCook ? cook.trimAttributesOnCook : cook.trimAttributes;
    out.ignoreParticleReadsForTrim = cook.ignoreParticleReadsForTrim;
    out.compressAttributes = cook.compressAttributes;
    out.optimize = true;

    for (const PlumeStoredParameter& parameter : value.userParameters) {
        auto type = AssetRequestType(names, parameter.name, parameter.type);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        if (!out.userParameters.TryPushBack(PlumeUserParameterDecl{parameter.name, type.Value()})) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    AssetRequestConstants constants(detail::PlumeCompilerAllocator());
    for (const ObjectHandle script : {value.systemSpawn.Handle(), value.systemUpdate.Handle()}) {
        if (auto added = AssetRequestAddScript(objects, names, script, constants, out); !added) {
            return added;
        }
    }

    for (usize index = 0; index < value.emitters.Size(); ++index) {
        const PlumeEmitterSlot& slot = value.emitters[index];
        auto version = AssetRequestVersion(objects, slot, out);
        if (!version) {
            return Result<void>::Failure(version.Error());
        }

        const PlumeEmitterVersion& data = *version.Value();
        auto emitter = AssetRequestEmitter(registry, slot, data);
        if (!emitter) {
            return Result<void>::Failure(emitter.Error());
        }

        if (!out.emitters.TryPushBack(emitter.Value())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        Array<PlumeSystemCompileEventHandler> handlers(detail::PlumeCompilerAllocator());
        if (auto moved = AssetRequestEventHandlers(registry, data, handlers); !moved) {
            return moved;
        }

        if (!out.eventHandlers.TryPushBack(Move(handlers))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        Array<PlumeSystemCompileSimStage> stages(detail::PlumeCompilerAllocator());
        if (auto moved = AssetRequestSimStages(registry, data, stages); !moved) {
            return moved;
        }

        if (!out.simStages.TryPushBack(Move(stages))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (auto text = AssetRequestNameText(names, slot.name, out.emitterNames); !text) {
            return text;
        }

        Array<Name> bound(detail::PlumeCompilerAllocator());
        Array<Name> previous(detail::PlumeCompilerAllocator());
        if (auto collected =
                AssetRequestRendererNames(objects, names, data, out.emitterNames[index].View(),
                                          out.renderDefaults, bound, previous);
            !collected) {
            return collected;
        }

        if (!out.rendererAttributes.TryPushBack(Move(bound)) ||
            !out.rendererPreviousAttributes.TryPushBack(Move(previous))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        // 비활성 slot은 컴파일하지 않으므로 즉시 상수·static 값을 모으지 않는다(UE도 비활성 이미터
        // 스크립트를 컴파일하지 않는다).
        if (!slot.enabled) {
            continue;
        }

        for (const ObjectHandle script :
             {data.emitterSpawn.Handle(), data.emitterUpdate.Handle(), data.particleSpawn.Handle(),
              data.particleUpdate.Handle()}) {
            if (auto added = AssetRequestAddScript(objects, names, script, constants, out);
                !added) {
                return added;
            }
        }
    }

    // 글을 다 모은 뒤에 가리킨다(배열이 자라는 동안 원소가 옮겨진다).
    for (usize index = 0; index < out.emitters.Size(); ++index) {
        out.emitters[index].name = out.emitterNames[index].View();
        out.emitters[index].eventHandlers = out.eventHandlers[index].View();
        out.emitters[index].simStages = out.simStages[index].View();
        out.emitters[index].rendererAttributes = out.rendererAttributes[index].View();
        out.emitters[index].rendererPreviousAttributes =
            out.rendererPreviousAttributes[index].View();
    }

    for (usize index = 0; index < out.constantNames.Size(); ++index) {
        const PlumeCompileConstant constant{out.constantNames[index].View(), constants.types[index],
                                            out.constantValues[index].View()};
        if (!out.rapidIterationValues.TryPushBack(constant)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    // 포트 함수 호출 판 올림(출력 노드 id는 그대로라 위에서 찾은 출력을 그대로 쓴다).
    if (auto upgraded = AssetRequestUpgrade(objects, out.systemGraph, out); !upgraded) {
        return upgraded;
    }

    for (PlumeSystemCompileEmitter& emitter : out.emitters) {
        if (auto upgraded = AssetRequestUpgrade(objects, emitter.document, out); !upgraded) {
            return upgraded;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> BuildPlumeSystemCompileRequest(ObjectRegistry& objects, ObjectHandle system,
                                            bool forCook, PlumeSystemCompileInputs& out) noexcept {
    // 실패하면 out을 쓰지 않는다(새 입력에 만들고 성공하면 옮긴다).
    PlumeSystemCompileInputs built(*out.registry);
    built.scripts = out.scripts;
    built.collections = out.collections;
    built.renderDefaults = out.renderDefaults;
    if (auto result = AssetRequestBuild(objects, system, forCook, built); !result) {
        return result;
    }

    out = Move(built);
    return Result<void>::Success();
}

} // namespace rocks

#endif
