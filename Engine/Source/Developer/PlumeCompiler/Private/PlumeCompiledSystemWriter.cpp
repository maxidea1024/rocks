#include <PlumeCompiler/PlumeCompiledSystemWriter.h>

#include "PlumeCompilerAllocator.h"
#include "PlumeCompilerLog.h"

#include <Core/Encoding/ByteWriter.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumeCompiledFormat.h>
#include <Plume/PlumeCompiledPortSourceData.h>
#include <Plume/PlumeCompiledScriptPorts.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeEngineConstants.h>
#include <Plume/PlumePortSourceKind.h>
#include <Plume/PlumePreviousUniform.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeCompiler/PlumeCompiledEmitter.h>
#include <PlumeCompiler/PlumeCompileTag.h>

namespace rocks {

namespace {

// 문자열·값 byte 정렬과 바이트 코드 정렬이다(06.12.11 PU4e3 공통 꼴).
constexpr usize CompiledWriteTextAlignment = 4;
constexpr usize CompiledWriteBytecodeAlignment = 8;
// 이미터 표지 bit다.
constexpr uint32 CompiledWriteEnabledFlag = 1u << 0;
constexpr uint32 CompiledWritePersistentIdsFlag = 1u << 1;
// 활성 이미터의 기본 스크립트 수다(입자 생성·갱신 — 처리기 스크립트가 그 뒤에 온다).
constexpr uint32 CompiledWriteEmitterScripts = 2;
// 시스템 스크립트 수다(시스템 생성·갱신).
constexpr usize CompiledWriteSystemScripts = 2;
// 처리기 표지 bit다(08.21.4절).
constexpr uint32 CompiledWriteRandomSpawnFlag = 1u << 0;
constexpr uint32 CompiledWriteUpdateInitialFlag = 1u << 1;

Result<void> CompiledWriteInvalid(const char* cause) noexcept {
    Log::Error(LogPlumeCompiler, "Plume compiled system was not written: {Cause}", cause);
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

void CompiledWritePad(ByteWriter& writer, usize alignment) noexcept {
    const usize rest = writer.Size() % alignment;
    writer.WriteZeros(rest == 0 ? 0 : alignment - rest);
}

// uint32 길이 + byte, 4 byte 정렬이다(문자열·값 byte).
void CompiledWriteBytes(ByteWriter& writer, Span<const uint8> bytes) noexcept {
    writer.WriteU32LE(static_cast<uint32>(bytes.Size()));
    writer.WriteBytes(bytes);
    CompiledWritePad(writer, CompiledWriteTextAlignment);
}

void CompiledWriteText(ByteWriter& writer, StringView text) noexcept {
    CompiledWriteBytes(
        writer, Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()));
}

void CompiledWriteBytecode(ByteWriter& writer, Span<const uint8> bytecode) noexcept {
    writer.WriteU32LE(static_cast<uint32>(bytecode.Size()));
    writer.WriteBytes(bytecode);
    CompiledWritePad(writer, CompiledWriteBytecodeAlignment);
}

// 타입 등록표 이름이다. 모르는 타입이면 거짓이다.
void CompiledWriteGuid(ByteWriter& writer, Guid id) noexcept {
    writer.WriteU64LE(id.high);
    writer.WriteU64LE(id.low);
}

bool CompiledWriteType(ByteWriter& writer, PlumeTypeId type) noexcept {
    const StringView name = PlumeTypeRegistry::Name(type);
    if (name.IsEmpty()) {
        return false;
    }

    CompiledWriteText(writer, name);
    return true;
}

bool CompiledWriteLayout(ByteWriter& writer, const PlumeDataSetLayout& layout) noexcept {
    writer.WriteU32LE(static_cast<uint32>(layout.VariableCount()));
    for (int32 index = 0; index < layout.VariableCount(); ++index) {
        const PlumeDataSetVariable variable = layout.Variable(index);
        CompiledWriteText(writer, variable.name);
        if (!CompiledWriteType(writer, variable.type)) {
            return false;
        }
    }

    return true;
}

void CompiledWriteScript(ByteWriter& writer, PlumeScriptRole role,
                         const PlumeCompiledScript& script) noexcept {
    writer.WriteU32LE(static_cast<uint32>(role));
    CompiledWriteBytecode(writer, script.vm.bytecode.View());
}

// 근원 이름 표 번호다(없으면 끝에 더한다 — 처음 나온 순서).
Result<int32> CompiledWriteNameIndex(Array<StringView>& names, StringView name) noexcept {
    for (usize index = 0; index < names.Size(); ++index) {
        if (names[index] == name) {
            return Result<int32>::Success(static_cast<int32>(index));
        }
    }

    if (!names.TryPushBack(name)) {
        return Result<int32>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<int32>::Success(static_cast<int32>(names.Size() - 1));
}

// 컬렉션 매개변수 표의 형식 차례다(Docs/Design/Plume/12-GameplayIntegration/
// 12.11-Pu11a1CollectionCompile.ko.md 12.11.7절 — 형식 순회에서 처음 가리킨 차례로 번호를 다시
// 매긴다). formatOf는 compiled.collectionParameters 번호 → 형식 번호(-1은 아직 안 씀), order는 형식
// 번호 → compiled 번호다. 가리키지 않은 줄은 쓰지 않는다.
struct CompiledWriteCollectionOrder {
    CompiledWriteCollectionOrder() noexcept
        : formatOf(detail::PlumeCompilerAllocator()), order(detail::PlumeCompilerAllocator()) {
    }

    Array<int32> formatOf;
    Array<int32> order;
};

// compiled 컬렉션 매개변수 index의 형식 번호다(처음이면 더한다).
Result<int32> CompiledWriteCollectionIndex(const PlumeCompiledSystem& compiled, int32 index,
                                           CompiledWriteCollectionOrder& collections) noexcept {
    if (index < 0 || static_cast<usize>(index) >= compiled.collectionParameters.Size()) {
        return Result<int32>::Failure(
            CompiledWriteInvalid("collection parameter source is out of range").Error());
    }

    while (collections.formatOf.Size() < compiled.collectionParameters.Size()) {
        if (!collections.formatOf.TryPushBack(-1)) {
            return Result<int32>::Failure(ErrorCode::OutOfMemory);
        }
    }

    int32& format = collections.formatOf[static_cast<usize>(index)];
    if (format < 0) {
        if (!collections.order.TryPushBack(index)) {
            return Result<int32>::Failure(ErrorCode::OutOfMemory);
        }

        format = static_cast<int32>(collections.order.Size() - 1);
    }

    return Result<int32>::Success(format);
}

// 근원 하나의 형식 번호다(엔진·User는 이름 표 번호, 인스턴스 속성·즉시 상수는 그 번호, 컬렉션은
// 컬렉션 매개변수 표의 형식 번호, Unbound는 -1). name은 근원을 읽는 이름이다(User 근원의 이름).
Result<int32> CompiledWriteSourceIndex(const PlumeCompiledSystem& compiled, StringView name,
                                       const PlumeUniformSource& source, Array<StringView>& names,
                                       CompiledWriteCollectionOrder& collections) noexcept {
    const Span<const PlumeEngineConstant> engine = PlumeEngineConstants();
    switch (source.kind) {
    case PlumeUniformSourceKind::InstanceAttribute:
        if (source.index < 0 || source.index >= compiled.instanceLayout.VariableCount()) {
            return Result<int32>::Failure(
                CompiledWriteInvalid("instance attribute source is out of range").Error());
        }

        return Result<int32>::Success(source.index);
    case PlumeUniformSourceKind::Engine:
        if (source.index < 0 || static_cast<usize>(source.index) >= engine.Size()) {
            return Result<int32>::Failure(
                CompiledWriteInvalid("engine source is out of range").Error());
        }

        return CompiledWriteNameIndex(names, engine[source.index].name);
    case PlumeUniformSourceKind::User:
        return CompiledWriteNameIndex(names, name);
    case PlumeUniformSourceKind::LiveConstant:
        if (source.index < 0 || static_cast<usize>(source.index) >= compiled.liveConstants.Size()) {
            return Result<int32>::Failure(
                CompiledWriteInvalid("live constant source is out of range").Error());
        }

        return Result<int32>::Success(source.index);
    case PlumeUniformSourceKind::Collection: {
        auto format = CompiledWriteCollectionIndex(compiled, source.index, collections);
        if (format &&
            !NameTextEquals(
                compiled.collectionParameters[static_cast<usize>(source.index)].name.View(),
                name)) {
            return Result<int32>::Failure(
                CompiledWriteInvalid("collection source does not match its parameter").Error());
        }

        return format;
    }
    case PlumeUniformSourceKind::Unbound:
        return Result<int32>::Success(-1);
    default:
        return Result<int32>::Failure(
            CompiledWriteInvalid("uniform source kind is unknown").Error());
    }
}

// 스크립트 하나의 uniform 표다(근원 index는 형식 뜻으로 바꾼다).
Result<void> CompiledWriteUniforms(ByteWriter& writer, const PlumeCompiledSystem& compiled,
                                   const PlumeCompiledScript& script, Array<StringView>& names,
                                   CompiledWriteCollectionOrder& collections) noexcept {
    if (script.uniformSources.Size() != script.uniforms.Size()) {
        return CompiledWriteInvalid("uniform sources do not match the uniforms");
    }

    writer.WriteU32LE(static_cast<uint32>(script.uniforms.Size()));
    for (usize index = 0; index < script.uniforms.Size(); ++index) {
        const PlumeCompiledUniform& uniform = script.uniforms[index];
        const PlumeUniformSource& source = script.uniformSources[index];
        // 이전 값 uniform(PREV_<이름>)의 User 근원 이름은 짝 이름이다(08.18.3절).
        StringView sourceName = uniform.name.View();
        if (source.previous) {
            const bool allowed = script.role == PlumeScriptRole::ParticleSpawnInterpolated &&
                                 (source.kind == PlumeUniformSourceKind::Engine ||
                                  source.kind == PlumeUniformSourceKind::User ||
                                  source.kind == PlumeUniformSourceKind::InstanceAttribute ||
                                  source.kind == PlumeUniformSourceKind::Collection);
            if (!allowed || !sourceName.StartsWith(PlumePreviousUniformPrefix,
                                                   StringComparison::CaseSensitive)) {
                return CompiledWriteInvalid("previous uniform source is not allowed");
            }

            sourceName = sourceName.SliceBytes(PlumePreviousUniformPrefix.ByteCount(),
                                               sourceName.ByteCount() -
                                                   PlumePreviousUniformPrefix.ByteCount());
        }

        // 시스템 단계의 컬렉션 읽기는 인스턴스 매개변수다(12.12.10절 — 묶음 공유 uniform이면 첫
        // 인스턴스 값을 모두가 읽는다).
        if (source.kind == PlumeUniformSourceKind::Collection &&
            (script.role == PlumeScriptRole::SystemSpawn ||
             script.role == PlumeScriptRole::SystemUpdate)) {
            return CompiledWriteInvalid("a system stage uniform reads a parameter collection");
        }

        auto written = CompiledWriteSourceIndex(compiled, sourceName, source, names, collections);
        if (!written) {
            return Result<void>::Failure(written.Error());
        }

        CompiledWriteText(writer, uniform.name.View());
        if (!CompiledWriteType(writer, uniform.type)) {
            return CompiledWriteInvalid("uniform type is not registered");
        }

        writer.WriteU32LE(uniform.firstSlot);
        writer.WriteU32LE(uniform.slotCount);
        writer.WriteU32LE(static_cast<uint32>(source.kind));
        writer.WriteU32LE(static_cast<uint32>(written.Value()));
        writer.WriteU32LE(static_cast<uint32>(source.emitter));
        writer.WriteU32LE(source.previous ? PlumeUniformSourcePreviousFlag : 0);
    }

    return Result<void>::Success();
}

// 스크립트 하나의 인스턴스 매개변수 표다(이름·타입·근원 — 8.15.4절). 근원은 Engine·User·
// Collection·Unbound만이다(Collection은 형식 16 — 12.12.10절).
Result<void> CompiledWriteInstanceParameters(ByteWriter& writer,
                                             const PlumeCompiledSystem& compiled,
                                             const PlumeCompiledScript& script,
                                             Array<StringView>& names,
                                             CompiledWriteCollectionOrder& collections) noexcept {
    if (script.parameterSources.Size() != script.parameters.Size()) {
        return CompiledWriteInvalid("parameter sources do not match the parameters");
    }

    writer.WriteU32LE(static_cast<uint32>(script.parameters.Size()));
    for (usize index = 0; index < script.parameters.Size(); ++index) {
        const PlumeCompiledParameter& parameter = script.parameters[index];
        const PlumeUniformSource& source = script.parameterSources[index];
        if (source.kind == PlumeUniformSourceKind::InstanceAttribute ||
            source.kind == PlumeUniformSourceKind::LiveConstant) {
            return CompiledWriteInvalid("parameter source kind is not allowed");
        }

        auto written =
            CompiledWriteSourceIndex(compiled, parameter.name.View(), source, names, collections);
        if (!written) {
            return Result<void>::Failure(written.Error());
        }

        CompiledWriteText(writer, parameter.name.View());
        if (!CompiledWriteType(writer, parameter.type)) {
            return CompiledWriteInvalid("parameter type is not registered");
        }

        writer.WriteU32LE(static_cast<uint32>(source.kind));
        writer.WriteU32LE(static_cast<uint32>(written.Value()));
        writer.WriteU32LE(static_cast<uint32>(source.emitter));
    }

    return Result<void>::Success();
}

void CompiledWriteStats(ByteWriter& writer, const PlumeCompiledScript& script) noexcept {
    writer.WriteU32LE(script.vm.instructionCount);
    writer.WriteU32LE(script.vm.registerCount);
    writer.WriteU32LE(script.vm.literalCount);
    writer.WriteU32LE(script.vm.uniformCount);
    writer.WriteU32LE(static_cast<uint32>(script.vm.bytecode.Size()));
}

// 구역 byte들이다(종류 순).
struct CompiledWriteSections {
    explicit CompiledWriteSections(Allocator& allocator) noexcept
        : systemScripts(allocator), emitterScripts(allocator), particleLayouts(allocator),
          systemLayout(allocator), parameterLayouts(allocator), liveConstants(allocator),
          stats(allocator), eventGenerators(allocator), eventHandlers(allocator),
          emitterOrder(allocator), staticVariables(allocator), portBindings(allocator),
          portSources(allocator), compileTags(allocator), gpuKernels(allocator) {
    }

    Array<uint8> systemScripts;
    Array<uint8> emitterScripts;
    Array<uint8> particleLayouts;
    Array<uint8> systemLayout;
    Array<uint8> parameterLayouts;
    Array<uint8> liveConstants;
    Array<uint8> stats;
    Array<uint8> eventGenerators;
    Array<uint8> eventHandlers;
    Array<uint8> emitterOrder;
    Array<uint8> staticVariables;
    Array<uint8> portBindings;
    Array<uint8> portSources;
    Array<uint8> compileTags;
    Array<uint8> gpuKernels;
};

Result<void> CompiledWriteEmitters(const PlumeCompiledSystem& compiled,
                                   CompiledWriteSections& sections) noexcept {
    ByteWriter scripts(sections.emitterScripts);
    ByteWriter layouts(sections.particleLayouts);
    scripts.WriteU32LE(static_cast<uint32>(compiled.emitters.Size()));
    layouts.WriteU32LE(static_cast<uint32>(compiled.emitters.Size()));
    for (const PlumeCompiledEmitter& emitter : compiled.emitters) {
        scripts.WriteU64LE(emitter.id.high);
        scripts.WriteU64LE(emitter.id.low);
        CompiledWriteText(scripts, emitter.name.View());
        // 정규 꼴: 비활성 이미터는 영속 ID 표지를 쓰지 않는다(읽기가 거부한다).
        const uint32 flags =
            (emitter.enabled ? CompiledWriteEnabledFlag : 0) |
            (emitter.enabled && emitter.persistentIds ? CompiledWritePersistentIdsFlag : 0);
        scripts.WriteU32LE(flags);
        if (emitter.eventHandlerScripts.Size() != emitter.eventHandlers.Size()) {
            return CompiledWriteInvalid("event handler scripts do not match the handlers");
        }

        const usize handlerScripts = emitter.enabled ? emitter.eventHandlerScripts.Size() : 0;
        scripts.WriteU32LE(emitter.enabled
                               ? CompiledWriteEmitterScripts + static_cast<uint32>(handlerScripts)
                               : 0);
        if (emitter.enabled) {
            // 보간 생성 이미터는 link 결과 역할이다(08.18.3절).
            CompiledWriteScript(scripts,
                                emitter.particleSpawn.role ==
                                        PlumeScriptRole::ParticleSpawnInterpolated
                                    ? PlumeScriptRole::ParticleSpawnInterpolated
                                    : PlumeScriptRole::ParticleSpawn,
                                emitter.particleSpawn);
            CompiledWriteScript(scripts, PlumeScriptRole::ParticleUpdate, emitter.particleUpdate);
            for (const PlumeCompiledScript& handler : emitter.eventHandlerScripts) {
                CompiledWriteScript(scripts, PlumeScriptRole::ParticleEvent, handler);
            }
        }

        // 단계 스크립트는 처리기 뒤에 따로 센다(08.32.9.1절 — 비활성 이미터는 0). 단계는 GPU
        // kernel의 단계 구역과 짝이라 kernel 없는 단계 스크립트는 쓰지 않는다.
        if (!emitter.simStageScripts.IsEmpty() && (!emitter.enabled || !emitter.hasGpuKernel)) {
            return CompiledWriteInvalid("simulation stage scripts belong to an emitter without a "
                                        "GPU kernel");
        }

        scripts.WriteU32LE(emitter.enabled ? static_cast<uint32>(emitter.simStageScripts.Size())
                                           : 0u);
        if (emitter.enabled) {
            for (const PlumeCompiledScript& stage : emitter.simStageScripts) {
                CompiledWriteScript(scripts, PlumeScriptRole::ParticleSimulationStage, stage);
            }
        }

        scripts.WriteU32LE(static_cast<uint32>(emitter.executionState));
        scripts.WriteU32LE(static_cast<uint32>(emitter.spawnInfos.Size()));
        for (const int32 variable : emitter.spawnInfos) {
            scripts.WriteU32LE(static_cast<uint32>(variable));
        }

        if (!emitter.enabled) {
            layouts.WriteU32LE(0);
        } else if (!CompiledWriteLayout(layouts, emitter.particleLayout)) {
            return CompiledWriteInvalid("particle attribute type is not registered");
        }
    }

    if (auto status = scripts.Status(); !status) {
        return status;
    }

    return layouts.Status();
}

// 형식 스크립트 차례다(시스템 생성·갱신, 활성 이미터 slot 차례로 입자 생성·갱신·처리기·단계 —
// 08.32.9.1절).
Result<void> CompiledWriteScriptList(const PlumeCompiledSystem& compiled,
                                     Array<const PlumeCompiledScript*>& scripts) noexcept {
    if (!scripts.TryPushBack(&compiled.systemSpawn) ||
        !scripts.TryPushBack(&compiled.systemUpdate)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const PlumeCompiledEmitter& emitter : compiled.emitters) {
        if (!emitter.enabled) {
            continue;
        }

        if (!scripts.TryPushBack(&emitter.particleSpawn) ||
            !scripts.TryPushBack(&emitter.particleUpdate)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        // 처리기 스크립트는 이미터 입자 생성·갱신 뒤다(08.21.4절).
        for (const PlumeCompiledScript& handler : emitter.eventHandlerScripts) {
            if (!scripts.TryPushBack(&handler)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        for (const PlumeCompiledScript& stage : emitter.simStageScripts) {
            if (!scripts.TryPushBack(&stage)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }
    }

    return Result<void>::Success();
}

// 이름 표 뒤의 컬렉션 표와 컬렉션 매개변수 표다(12.11.7절). 포트 근원 Collection(이름·타입으로
// 가리킴)도 스크립트 다음 차례로 번호를 정한다. 컬렉션 표는 매개변수 표에서 처음 나온 차례다.
Result<void> CompiledWriteCollections(ByteWriter& writer, const PlumeCompiledSystem& compiled,
                                      CompiledWriteCollectionOrder& collections) noexcept {
    for (const PlumeCompiledPortSourceData& source : compiled.portSources) {
        if (source.kind != PlumePortSourceKind::Collection) {
            continue;
        }

        int32 found = -1;
        for (usize index = 0; index < compiled.collectionParameters.Size() && found < 0; ++index) {
            const PlumeCompiledCollectionParameterData& parameter =
                compiled.collectionParameters[index];
            if (parameter.type == source.type &&
                NameTextEquals(parameter.name.View(), source.name.View())) {
                found = static_cast<int32>(index);
            }
        }

        if (found < 0) {
            return CompiledWriteInvalid("collection port source has no collection parameter");
        }

        if (auto written = CompiledWriteCollectionIndex(compiled, found, collections); !written) {
            return Result<void>::Failure(written.Error());
        }
    }

    Array<int32> collectionFormat(detail::PlumeCompilerAllocator());
    Array<int32> collectionOrder(detail::PlumeCompilerAllocator());
    while (collectionFormat.Size() < compiled.collections.Size()) {
        if (!collectionFormat.TryPushBack(-1)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    for (const int32 index : collections.order) {
        const int32 collection =
            compiled.collectionParameters[static_cast<usize>(index)].collection;
        if (collection < 0 || static_cast<usize>(collection) >= compiled.collections.Size()) {
            return CompiledWriteInvalid("collection parameter collection is out of range");
        }

        if (collectionFormat[static_cast<usize>(collection)] < 0) {
            if (!collectionOrder.TryPushBack(collection)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            collectionFormat[static_cast<usize>(collection)] =
                static_cast<int32>(collectionOrder.Size() - 1);
        }
    }

    writer.WriteU32LE(static_cast<uint32>(collectionOrder.Size()));
    for (const int32 index : collectionOrder) {
        const PlumeCompiledCollectionData& collection =
            compiled.collections[static_cast<usize>(index)];
        CompiledWriteGuid(writer, collection.asset.value);
        CompiledWriteText(writer, collection.collectionNamespace.View());
    }

    writer.WriteU32LE(static_cast<uint32>(collections.order.Size()));
    for (const int32 index : collections.order) {
        const PlumeCompiledCollectionParameterData& parameter =
            compiled.collectionParameters[static_cast<usize>(index)];
        writer.WriteU32LE(
            static_cast<uint32>(collectionFormat[static_cast<usize>(parameter.collection)]));
        CompiledWriteText(writer, parameter.name.View());
        if (!CompiledWriteType(writer, parameter.type)) {
            return CompiledWriteInvalid("collection parameter type is not registered");
        }
    }

    return Result<void>::Success();
}

Result<void> CompiledWriteParameters(const PlumeCompiledSystem& compiled,
                                     CompiledWriteSections& sections) noexcept {
    Array<const PlumeCompiledScript*> scripts(detail::PlumeCompilerAllocator());
    if (auto listed = CompiledWriteScriptList(compiled, scripts); !listed) {
        return listed;
    }

    Array<StringView> names(detail::PlumeCompilerAllocator());
    CompiledWriteCollectionOrder collections;
    ByteWriter parameters(sections.parameterLayouts);
    ByteWriter stats(sections.stats);
    parameters.WriteU32LE(static_cast<uint32>(scripts.Size()));
    stats.WriteU32LE(static_cast<uint32>(scripts.Size()));
    for (const PlumeCompiledScript* script : scripts) {
        if (auto written = CompiledWriteUniforms(parameters, compiled, *script, names, collections);
            !written) {
            return written;
        }

        if (auto written =
                CompiledWriteInstanceParameters(parameters, compiled, *script, names, collections);
            !written) {
            return written;
        }

        CompiledWriteStats(stats, *script);
    }

    parameters.WriteU32LE(static_cast<uint32>(names.Size()));
    for (const StringView name : names) {
        CompiledWriteText(parameters, name);
    }

    if (auto written = CompiledWriteCollections(parameters, compiled, collections); !written) {
        return written;
    }

    if (auto status = parameters.Status(); !status) {
        return status;
    }

    return stats.Status();
}

Result<void> CompiledWriteLiveConstants(const PlumeCompiledSystem& compiled,
                                        CompiledWriteSections& sections) noexcept {
    if (compiled.liveConstants.IsEmpty()) {
        return Result<void>::Success();
    }

    ByteWriter writer(sections.liveConstants);
    writer.WriteU32LE(static_cast<uint32>(compiled.liveConstants.Size()));
    for (const PlumeLiveConstant& constant : compiled.liveConstants) {
        CompiledWriteText(writer, constant.name.View());
        if (!CompiledWriteType(writer, constant.type)) {
            return CompiledWriteInvalid("live constant type is not registered");
        }

        CompiledWriteBytes(writer, constant.defaultValue.View());
        CompiledWriteBytes(writer, constant.value.View());
    }

    return writer.Status();
}

// static 변수 기록 구역이다(10.17.2절 — 기록이 없으면 구역도 없다).
Result<void> CompiledWriteStaticVariables(const PlumeCompiledSystem& compiled,
                                          CompiledWriteSections& sections) noexcept {
    if (compiled.staticVariables.IsEmpty()) {
        return Result<void>::Success();
    }

    // 읽기가 거절할 차례(ASCII 대소문자 무시 순이 아니거나 같은 이름)는 쓰지 않는다.
    for (usize index = 1; index < compiled.staticVariables.Size(); ++index) {
        if (CompareIgnoringAsciiCase(compiled.staticVariables[index - 1].name.View(),
                                     compiled.staticVariables[index].name.View()) >= 0) {
            return CompiledWriteInvalid("static variable names are not in order or appear twice");
        }
    }

    ByteWriter writer(sections.staticVariables);
    writer.WriteU32LE(static_cast<uint32>(compiled.staticVariables.Size()));
    for (const PlumeCompiledStaticVariable& variable : compiled.staticVariables) {
        CompiledWriteText(writer, variable.name.View());
        if (!CompiledWriteType(writer, variable.type)) {
            return CompiledWriteInvalid("static variable type is not registered");
        }

        writer.WriteU32LE(static_cast<uint32>(variable.value));
        // 표지(bit 0 — 스크립트끼리 값이 다름, 형식 판 11).
        writer.WriteU32LE(variable.scriptsDiffer ? PlumeStaticVariableScriptsDifferFlag : 0u);
    }

    return writer.Status();
}

// 형식 스크립트 수다(ParameterLayouts 차례 — 시스템 생성·갱신, 활성 이미터의 입자 생성·갱신·
// 처리기·단계).
usize CompiledWriteScriptCount(const PlumeCompiledSystem& compiled) noexcept {
    usize count = CompiledWriteSystemScripts;
    for (const PlumeCompiledEmitter& emitter : compiled.emitters) {
        if (emitter.enabled) {
            count += CompiledWriteEmitterScripts + emitter.eventHandlerScripts.Size() +
                     emitter.simStageScripts.Size();
        }
    }

    return count;
}

// 외부 함수 선언의 가변 핀 목록 하나다(버전 17 — 12-GameplayIntegration/
// 12.15-Pu11c1ChannelPorts.ko.md 12.15.3절): 수, (이름, 타입) 차례.
void CompiledWriteVariadic(ByteWriter& writer,
                           const Array<PlumeCompiledVariadicPin>& pins) noexcept {
    writer.WriteU32LE(static_cast<uint32>(pins.Size()));
    for (const PlumeCompiledVariadicPin& pin : pins) {
        CompiledWriteText(writer, pin.name.View());
        CompiledWriteText(writer, pin.type.View());
    }
}

// 포트 원소 하나다(09.8.8절 형식).
bool CompiledWritePort(ByteWriter& writer, const PlumeCompiledPortData& port) noexcept {
    CompiledWriteText(writer, port.name.View());
    if (!CompiledWriteType(writer, port.type)) {
        return false;
    }

    writer.WriteU8(static_cast<uint8>(port.kind));
    writer.WriteU8(static_cast<uint8>(port.owner));
    writer.WriteU16LE(0);
    writer.WriteU32LE(static_cast<uint32>(port.emitter));
    CompiledWriteGuid(writer, port.script.value);
    CompiledWriteGuid(writer, port.scriptVersion);
    CompiledWriteGuid(writer, port.node);
    CompiledWriteText(writer, port.mapRead.View());
    writer.WriteU32LE(static_cast<uint32>(port.mapWrites.Size()));
    for (const String& write : port.mapWrites) {
        CompiledWriteText(writer, write.View());
    }

    CompiledWriteText(writer, port.sourceEmitter.View());
    writer.WriteU32LE(port.source);
    return true;
}

// 포트 결합 구역이다(09.8.8절 — 모든 스크립트가 원소 0이면 합성이 portBindings를 비워 구역이
// 없다).
Result<void> CompiledWritePortBindings(const PlumeCompiledSystem& compiled,
                                       CompiledWriteSections& sections) noexcept {
    if (compiled.portBindings.IsEmpty()) {
        return Result<void>::Success();
    }

    if (compiled.portBindings.Size() != CompiledWriteScriptCount(compiled)) {
        return CompiledWriteInvalid("port bindings do not match the scripts");
    }

    ByteWriter writer(sections.portBindings);
    for (const PlumeCompiledScriptPorts& script : compiled.portBindings) {
        writer.WriteU32LE(static_cast<uint32>(script.ports.Size()));
        for (const PlumeCompiledPortData& port : script.ports) {
            if (!CompiledWritePort(writer, port)) {
                return CompiledWriteInvalid("port type is not registered");
            }
        }

        writer.WriteU32LE(static_cast<uint32>(script.externals.Size()));
        for (const PlumeCompiledExternalData& external : script.externals) {
            writer.WriteU16LE(external.port);
            writer.WriteU16LE(0);
            CompiledWriteText(writer, external.function.View());
            writer.WriteU32LE(external.functionVersion);
            writer.WriteU32LE(static_cast<uint32>(external.specifiers.Size()));
            for (const PlumeCompiledSpecifierData& specifier : external.specifiers) {
                CompiledWriteText(writer, specifier.key.View());
                CompiledWriteText(writer, specifier.value.View());
            }

            // 가변 핀 목록(버전 17 — 12.15.3절): 입력, 출력 차례로 수와 (이름, 타입).
            CompiledWriteVariadic(writer, external.variadicInputs);
            CompiledWriteVariadic(writer, external.variadicOutputs);
        }
    }

    return writer.Status();
}

// 컴파일 태그 종류다(Docs/Design/Plume/09-DataPorts/09.19-Pu8g2DebugDrawPort.ko.md 9.19.4절).
constexpr uint8 CompiledWriteTagValue = 0;
constexpr uint8 CompiledWriteTagSource = 1;

// 컴파일 태그 구역이다(9.19.4절 — 스크립트마다 실행 태그, 편집기 태그는 쓰지 않는다). 태그가
// 하나도 없으면 쓰지 않는다(정규 꼴).
Result<void> CompiledWriteCompileTags(const PlumeCompiledSystem& compiled,
                                      CompiledWriteSections& sections) noexcept {
    Array<const PlumeCompiledScript*> scripts(detail::PlumeCompilerAllocator());
    if (auto listed = CompiledWriteScriptList(compiled, scripts); !listed) {
        return listed;
    }

    bool any = false;
    for (const PlumeCompiledScript* script : scripts) {
        any = any || !script->compileTags.IsEmpty();
    }

    if (!any) {
        return Result<void>::Success();
    }

    ByteWriter writer(sections.compileTags);
    writer.WriteU32LE(static_cast<uint32>(scripts.Size()));
    for (const PlumeCompiledScript* script : scripts) {
        writer.WriteU32LE(static_cast<uint32>(script->compileTags.Size()));
        for (const PlumeCompileTag& tag : script->compileTags) {
            CompiledWriteText(writer, tag.name.View());
            if (!CompiledWriteType(writer, tag.type)) {
                return CompiledWriteInvalid("compile tag type is not registered");
            }

            const bool source = !tag.source.IsEmpty();
            writer.WriteU8(source ? CompiledWriteTagSource : CompiledWriteTagValue);
            writer.WriteU8(0);
            writer.WriteU16LE(0);
            if (source) {
                CompiledWriteText(writer, tag.source.View());
            } else {
                CompiledWriteBytes(writer, tag.value.View());
            }
        }
    }

    return writer.Status();
}

// GPU kernel 표지 bit다(08.27.3절).
constexpr uint16 CompiledWriteGpuIds = 1u << 0;
constexpr uint16 CompiledWriteGpuCompaction = 1u << 1;
constexpr uint16 CompiledWriteGpuNoise = 1u << 2;
constexpr uint16 CompiledWriteGpuRandom = 1u << 3;

void CompiledWriteGpuThreads(ByteWriter& writer,
                             Span<const PlumeGpuThreadUniform> threads) noexcept {
    writer.WriteU32LE(static_cast<uint32>(threads.Size()));
    for (const PlumeGpuThreadUniform& thread : threads) {
        writer.WriteU16LE(thread.slot);
        writer.WriteU8(static_cast<uint8>(thread.value));
        writer.WriteU8(0);
    }
}

// 켜진 단계 수 상한이다(UE SimulationStageBodyMax — 08.32.9.4절).
constexpr usize CompiledWriteMaxStages = 100;
// 단계 표지 bit다(08.32.9.3절).
constexpr uint8 CompiledWriteStageWritesParticles = 1u << 0;
constexpr uint8 CompiledWriteStagePartial = 1u << 1;
constexpr uint8 CompiledWriteStageWritesAlive = 1u << 2;
constexpr uint8 CompiledWriteStageState = 1u << 3;

// kernel의 단계 구역과 묶음 구역이다(08.32.9.3절 — 포트 구역 뒤, 원문 앞).
Result<void> CompiledWriteGpuStages(ByteWriter& writer,
                                    const PlumeCompiledEmitter& emitter) noexcept {
    const usize count = emitter.simStageScripts.Size();
    if (emitter.simStageInfos.Size() != count || emitter.gpuStageThreads.Size() != count ||
        emitter.gpuKernel.stageUniformSlots.Size() != count) {
        return CompiledWriteInvalid("simulation stage results do not match the stage scripts");
    }

    if (emitter.simStageLoops.IsEmpty()) {
        return CompiledWriteInvalid("a GPU kernel has no simulation stage loop ranges");
    }

    // 읽기가 거절할 꼴(단계 수 상한·uniform slot 수 — 08.32.9.4절)은 쓰지 않는다.
    if (count > CompiledWriteMaxStages) {
        return CompiledWriteInvalid("a GPU kernel has too many simulation stages");
    }

    for (usize index = 0; index < count; ++index) {
        if (emitter.gpuKernel.stageUniformSlots[index] !=
            emitter.simStageScripts[index].vm.uniformCount) {
            return CompiledWriteInvalid(
                "simulation stage uniform slots do not match the stage script");
        }
    }

    writer.WriteU32LE(static_cast<uint32>(count));
    for (usize index = 0; index < count; ++index) {
        const PlumeCompiledSimStageInfo& info = emitter.simStageInfos[index];
        const uint8 flags = (info.writesParticles ? CompiledWriteStageWritesParticles : 0) |
                            (info.partialParticleUpdate ? CompiledWriteStagePartial : 0) |
                            (info.writesAlive ? CompiledWriteStageWritesAlive : 0) |
                            (info.stateIteration ? CompiledWriteStageState : 0);
        writer.WriteU64LE(info.id.high);
        writer.WriteU64LE(info.id.low);
        CompiledWriteText(writer, info.name.View());
        writer.WriteU8(static_cast<uint8>(info.source));
        writer.WriteU8(static_cast<uint8>(info.executeBehavior));
        writer.WriteU8(static_cast<uint8>(info.dispatchType));
        writer.WriteU8(static_cast<uint8>(info.elementType));
        writer.WriteU8(flags);
        writer.WriteU8(0);
        writer.WriteU16LE(0);
        writer.WriteU32LE(info.threadX);
        writer.WriteU32LE(info.threadY);
        writer.WriteU32LE(info.threadZ);
        CompiledWriteText(writer, info.enabledBinding.View());
        writer.WriteU32LE(static_cast<uint32>(info.numIterations));
        CompiledWriteText(writer, info.numIterationsBinding.View());
        writer.WriteU32LE(static_cast<uint32>(info.elementCountX));
        CompiledWriteText(writer, info.elementCountBindingX.View());
        writer.WriteU32LE(static_cast<uint32>(info.elementCountY));
        CompiledWriteText(writer, info.elementCountBindingY.View());
        writer.WriteU32LE(static_cast<uint32>(info.elementCountZ));
        CompiledWriteText(writer, info.elementCountBindingZ.View());
        CompiledWriteText(writer, info.iterationPort.View());
        writer.WriteU32LE(static_cast<uint32>(info.stateComponent));
        writer.WriteU32LE(static_cast<uint32>(info.stateMin));
        writer.WriteU32LE(static_cast<uint32>(info.stateMax));
        writer.WriteU32LE(emitter.gpuKernel.stageUniformSlots[index]);
        CompiledWriteGpuThreads(writer, emitter.gpuStageThreads[index].View());
        writer.WriteU32LE(static_cast<uint32>(info.setAttributes.Size()));
        for (const uint16 variable : info.setAttributes) {
            writer.WriteU16LE(variable);
        }

        if (info.setAttributes.Size() % 2 != 0) {
            writer.WriteU16LE(0);
        }
    }

    writer.WriteU32LE(static_cast<uint32>(emitter.simStageLoops.Size()));
    for (const PlumeCompiledSimStageLoop& loop : emitter.simStageLoops) {
        writer.WriteU32LE(static_cast<uint32>(loop.numLoops));
        CompiledWriteText(writer, loop.numLoopsBinding.View());
        writer.WriteU32LE(loop.start);
        writer.WriteU32LE(loop.end);
    }

    return Result<void>::Success();
}

// GPU kernel 구역이다(Docs/Design/Plume/08-Simulation/08.27-Pu9b1GpuCompileFormat.ko.md 8.27.3절 —
// 이미터 차례, kernel이 하나도 없으면 쓰지 않는다).
Result<void> CompiledWriteGpuKernels(const PlumeCompiledSystem& compiled,
                                     CompiledWriteSections& sections) noexcept {
    uint32 count = 0;
    for (const PlumeCompiledEmitter& emitter : compiled.emitters) {
        count += emitter.hasGpuKernel ? 1u : 0u;
    }

    if (count == 0) {
        return Result<void>::Success();
    }

    ByteWriter writer(sections.gpuKernels);
    writer.WriteU32LE(count);
    for (usize index = 0; index < compiled.emitters.Size(); ++index) {
        const PlumeCompiledEmitter& emitter = compiled.emitters[index];
        if (!emitter.hasGpuKernel) {
            continue;
        }

        const PlumeGpuKernelInfo& info = emitter.gpuKernel.info;
        const uint16 flags = (info.usesIds ? CompiledWriteGpuIds : 0) |
                             (info.usesCompaction ? CompiledWriteGpuCompaction : 0) |
                             (info.usesNoise ? CompiledWriteGpuNoise : 0) |
                             (info.usesRandom ? CompiledWriteGpuRandom : 0);
        writer.WriteU32LE(static_cast<uint32>(index));
        writer.WriteU16LE(info.floatComponents);
        writer.WriteU16LE(info.intComponents);
        writer.WriteU16LE(info.halfComponents);
        writer.WriteU16LE(flags);
        writer.WriteU32LE(info.spawnUniformSlots);
        writer.WriteU32LE(info.updateUniformSlots);
        CompiledWriteGpuThreads(writer, emitter.gpuSpawnThreads.View());
        CompiledWriteGpuThreads(writer, emitter.gpuUpdateThreads.View());
        // 포트 구역(08.28-Pu9g1PortGpuFunctions.ko.md 8.28.6절).
        writer.WriteU32LE(info.portWords);
        writer.WriteU32LE(static_cast<uint32>(emitter.gpuPorts.Size()));
        for (const PlumeGpuKernelPort& port : emitter.gpuPorts) {
            writer.WriteU8(port.side);
            writer.WriteU8(0);
            writer.WriteU16LE(port.slot);
            writer.WriteU16LE(port.base);
            writer.WriteU16LE(port.words);
            writer.WriteU16LE(0);
        }

        if (auto stages = CompiledWriteGpuStages(writer, emitter); !stages) {
            return stages;
        }

        CompiledWriteText(writer, emitter.gpuKernel.source.View());
    }

    return writer.Status();
}

// 포트 근원 구역이다(09.9.4절 — portBindings와 함께 있거나 함께 없다).
Result<void> CompiledWritePortSources(const PlumeCompiledSystem& compiled,
                                      CompiledWriteSections& sections) noexcept {
    if (compiled.portSources.IsEmpty() != compiled.portBindings.IsEmpty()) {
        return CompiledWriteInvalid("port sources do not match the port bindings");
    }

    if (compiled.portSources.IsEmpty()) {
        return Result<void>::Success();
    }

    ByteWriter writer(sections.portSources);
    writer.WriteU32LE(static_cast<uint32>(compiled.portSources.Size()));
    for (const PlumeCompiledPortSourceData& source : compiled.portSources) {
        writer.WriteU8(static_cast<uint8>(source.kind));
        writer.WriteU8(0);
        writer.WriteU16LE(0);
        if (!CompiledWriteType(writer, source.type)) {
            return CompiledWriteInvalid("port source type is not registered");
        }

        CompiledWriteText(writer, source.name.View());
        writer.WriteU32LE(static_cast<uint32>(source.script));
        writer.WriteU32LE(static_cast<uint32>(source.element));
    }

    return writer.Status();
}

// 이벤트 생성기·처리기·실행 순서 구역이다(08.21.4절 — 이벤트가 없어도 쓴다).
Result<void> CompiledWriteEvents(const PlumeCompiledSystem& compiled,
                                 CompiledWriteSections& sections) noexcept {
    ByteWriter generators(sections.eventGenerators);
    ByteWriter handlers(sections.eventHandlers);
    generators.WriteU32LE(static_cast<uint32>(compiled.emitters.Size()));
    handlers.WriteU32LE(static_cast<uint32>(compiled.emitters.Size()));
    for (const PlumeCompiledEmitter& emitter : compiled.emitters) {
        generators.WriteU32LE(static_cast<uint32>(emitter.eventGenerators.Size()));
        for (const PlumeCompiledEventGenerator& generator : emitter.eventGenerators) {
            CompiledWriteText(generators, generator.name.View());
            if (!CompiledWriteLayout(generators, generator.layout)) {
                return CompiledWriteInvalid("event payload type is not registered");
            }

            generators.WriteU32LE(static_cast<uint32>(generator.spawnDataSet));
            generators.WriteU32LE(static_cast<uint32>(generator.updateDataSet));
        }

        handlers.WriteU32LE(static_cast<uint32>(emitter.eventHandlers.Size()));
        for (const PlumeCompiledEventHandler& handler : emitter.eventHandlers) {
            handlers.WriteU64LE(handler.id.high);
            handlers.WriteU64LE(handler.id.low);
            handlers.WriteU32LE(static_cast<uint32>(handler.mode));
            handlers.WriteU32LE(static_cast<uint32>(handler.spawnNumber));
            handlers.WriteU32LE(static_cast<uint32>(handler.maxEventsPerFrame));
            handlers.WriteU32LE(static_cast<uint32>(handler.minSpawnNumber));
            handlers.WriteU32LE((handler.randomSpawnNumber ? CompiledWriteRandomSpawnFlag : 0) |
                                (handler.updateInitialValues ? CompiledWriteUpdateInitialFlag : 0));
            handlers.WriteU32LE(static_cast<uint32>(handler.sourceEmitter));
            handlers.WriteU32LE(static_cast<uint32>(handler.sourceGenerator));
        }
    }

    ByteWriter order(sections.emitterOrder);
    order.WriteU32LE(static_cast<uint32>(compiled.emitterOrder.Size()));
    for (const int32 slot : compiled.emitterOrder) {
        order.WriteU32LE(static_cast<uint32>(slot));
    }

    if (auto status = generators.Status(); !status) {
        return status;
    }

    if (auto status = handlers.Status(); !status) {
        return status;
    }

    return order.Status();
}

} // namespace

Result<void> WritePlumeCompiledSystemData(const PlumeCompiledSystem& compiled,
                                          Array<uint8>& out) noexcept {
    if (!compiled.succeeded) {
        return CompiledWriteInvalid("the compile did not succeed");
    }

    CompiledWriteSections sections(detail::PlumeCompilerAllocator());
    ByteWriter system(sections.systemScripts);
    CompiledWriteScript(system, PlumeScriptRole::SystemSpawn, compiled.systemSpawn);
    CompiledWriteScript(system, PlumeScriptRole::SystemUpdate, compiled.systemUpdate);
    if (auto status = system.Status(); !status) {
        return status;
    }

    ByteWriter instance(sections.systemLayout);
    if (!CompiledWriteLayout(instance, compiled.instanceLayout)) {
        return CompiledWriteInvalid("instance attribute type is not registered");
    }

    instance.WriteU32LE(static_cast<uint32>(compiled.systemExecutionState));
    if (auto status = instance.Status(); !status) {
        return status;
    }

    if (auto written = CompiledWriteEmitters(compiled, sections); !written) {
        return written;
    }

    if (auto written = CompiledWriteParameters(compiled, sections); !written) {
        return written;
    }

    if (auto written = CompiledWriteLiveConstants(compiled, sections); !written) {
        return written;
    }

    if (auto written = CompiledWriteEvents(compiled, sections); !written) {
        return written;
    }

    if (auto written = CompiledWriteStaticVariables(compiled, sections); !written) {
        return written;
    }

    if (auto written = CompiledWritePortBindings(compiled, sections); !written) {
        return written;
    }

    if (auto written = CompiledWritePortSources(compiled, sections); !written) {
        return written;
    }

    if (auto written = CompiledWriteCompileTags(compiled, sections); !written) {
        return written;
    }

    if (auto written = CompiledWriteGpuKernels(compiled, sections); !written) {
        return written;
    }

    const PlumeCompiledSectionView views[] = {
        {PlumeCompiledSection::SystemScripts, sections.systemScripts.View()},
        {PlumeCompiledSection::EmitterScripts, sections.emitterScripts.View()},
        {PlumeCompiledSection::ParticleLayouts, sections.particleLayouts.View()},
        {PlumeCompiledSection::SystemLayout, sections.systemLayout.View()},
        {PlumeCompiledSection::ParameterLayouts, sections.parameterLayouts.View()},
        {PlumeCompiledSection::PortBindings, sections.portBindings.View()},
        {PlumeCompiledSection::LiveConstants, sections.liveConstants.View()},
        {PlumeCompiledSection::Stats, sections.stats.View()},
        {PlumeCompiledSection::EventGenerators, sections.eventGenerators.View()},
        {PlumeCompiledSection::EventHandlers, sections.eventHandlers.View()},
        {PlumeCompiledSection::EmitterOrder, sections.emitterOrder.View()},
        {PlumeCompiledSection::StaticVariables, sections.staticVariables.View()},
        {PlumeCompiledSection::PortSources, sections.portSources.View()},
        {PlumeCompiledSection::CompileTags, sections.compileTags.View()},
        {PlumeCompiledSection::GpuKernels, sections.gpuKernels.View()}};
    if (auto written = WritePlumeCompiledSystem(Span<const PlumeCompiledSectionView>(views), out);
        !written) {
        return written;
    }

    // 쓴 byte를 같은 읽기로 확인한다(컴파일러 결함이 런타임 로드가 아니라 쿠킹 때 드러난다).
    PlumeCompiledSystemData check;
    if (auto read = ReadPlumeCompiledSystemData(out.View(), check); !read) {
        out.Clear();
        if (read.Error() == ErrorCode::OutOfMemory) {
            return read;
        }

        Log::Error(LogPlumeCompiler, "Plume compiled system was not written: {Cause}",
                   "the written bytes failed the read check");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

} // namespace rocks
