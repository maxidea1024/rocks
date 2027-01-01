#include "PlumeCompilerAllocator.h"
#include <Plume/PlumeEmitterNameRules.h>
#include "PlumeScriptTranslator.h"
#include "PlumeTranslatorNames.h"

#include <Core/Move.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeCompiler/PlumeIrOptimize.h>
#include <PlumeCompiler/PlumeScriptCompiler.h>
#include <PlumeCompiler/PlumeVmBackend.h>

// 단계 스크립트 컴파일 입구다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.4절).
namespace rocks {

namespace {

// 요청 단위 메시지다(위치는 단계 role과 이미터 — 06.12.11 PU4e5, callPath 빔).
bool CompilerAddMessage(PlumeCompiledScript& result, PlumeCompileMessageCode code,
                        StringView subject, PlumeScriptRole role, Guid emitter = Guid()) noexcept {
    PlumeCompileMessage message(detail::PlumeCompilerAllocator());
    message.severity = PlumeCompileMessageSeverity(code);
    message.code = code;
    message.role = role;
    message.emitter = emitter;
    return message.subject.TryAppend(subject) && result.messages.TryPushBack(Move(message));
}

bool CompilerIsInstanceRole(PlumeScriptRole role) noexcept {
    return role == PlumeScriptRole::SystemSpawn || role == PlumeScriptRole::SystemUpdate ||
           role == PlumeScriptRole::EmitterSpawn || role == PlumeScriptRole::EmitterUpdate;
}

// 이미터 이름 검사다(InvalidEmitterName·DuplicateEmitter). 오류가 있으면 valid가 거짓이다. false는
// 할당 실패뿐이다.
bool CompilerCheckEmitters(const PlumeScriptCompileRequest& request, PlumeCompiledScript& result,
                           bool& valid) noexcept {
    valid = true;
    const bool standalone = request.role == PlumeScriptRole::EmitterSpawn ||
                            request.role == PlumeScriptRole::EmitterUpdate;
    const bool systemStage = request.role == PlumeScriptRole::SystemSpawn ||
                             request.role == PlumeScriptRole::SystemUpdate;
    // 시스템 단계에는 이미터 이름이 없다(있으면 시스템 틀에 이미터 별칭이 걸린다 — 조용한 의미
    // 바꿈을 막는다).
    const bool unexpected = systemStage && !request.emitterName.IsEmpty();
    if (unexpected || ((standalone || !request.emitterName.IsEmpty()) &&
                       !PlumeIsValidEmitterName(request.emitterName))) {
        valid = false;
        if (!CompilerAddMessage(result, PlumeCompileMessageCode::InvalidEmitterName,
                                request.emitterName, request.role)) {
            return false;
        }
    }

    for (usize index = 0; index < request.emitters.Size(); ++index) {
        const PlumeStageEmitter& emitter = request.emitters[index];
        if (!PlumeIsValidEmitterName(emitter.name)) {
            valid = false;
            if (!CompilerAddMessage(result, PlumeCompileMessageCode::InvalidEmitterName,
                                    emitter.name, request.role, emitter.id)) {
                return false;
            }

            continue;
        }

        bool duplicate = false;
        for (usize earlier = 0; earlier < index; ++earlier) {
            duplicate = duplicate || request.emitters[earlier].id == emitter.id ||
                        EqualsIgnoringAsciiCase(request.emitters[earlier].name, emitter.name);
        }

        if (duplicate) {
            valid = false;
            if (!CompilerAddMessage(result, PlumeCompileMessageCode::DuplicateEmitter, emitter.name,
                                    request.role, emitter.id)) {
                return false;
            }
        }
    }

    return true;
}

// IR 조립기·VM 백엔드 거부의 메시지다: 한도 초과는 스크립트 크기, 나머지는 컴파일러 결함이다.
PlumeCompileMessageCode CompilerFailureCode(ErrorCode error) noexcept {
    return error == ErrorCode::CapacityExceeded ? PlumeCompileMessageCode::ScriptTooLarge
                                                : PlumeCompileMessageCode::InternalError;
}

// IR을 최적화해 script를 바꾼다(6.12.9절 PU4d1). 거부는 메시지(한도 초과는 스크립트 크기, 나머지는
// 컴파일러 결함)이고 false는 할당 실패뿐이다.
bool CompilerOptimize(plume_compiler_detail::PlumeScriptTranslator& translator,
                      const PlumeScriptCompileRequest& request, PlumeIrScript& script,
                      PlumeIrOptimizeStats& stats) noexcept {
    auto optimized = OptimizePlumeIr(script, stats);
    if (optimized) {
        script = Move(optimized.Value());
        return true;
    }

    if (optimized.Error() == ErrorCode::OutOfMemory) {
        return false;
    }

    translator.Report(CompilerFailureCode(optimized.Error()), request.outputNode, Name(),
                      "IR optimizer");
    return true;
}

// 이름 글 순(byte 순)으로 정렬한다. 같은 글은 없다(호출자가 중복을 뺐다).
void CompilerSortNames(const plume_compiler_detail::PlumeScriptTranslator& translator,
                       Array<Name>& names) noexcept {
    for (usize index = 1; index < names.Size(); ++index) {
        const Name key = names[index];
        NameLease keyLease;
        const StringView keyText = translator.NameText(key, keyLease);
        usize slot = index;
        while (slot > 0) {
            NameLease lease;
            if (StringView::CompareBytes(translator.NameText(names[slot - 1], lease), keyText) <=
                0) {
                break;
            }

            names[slot] = names[slot - 1];
            --slot;
        }

        names[slot] = key;
    }
}

// static 변수 기록을 이름 byte 차례로 둔다(결과 결정성 — 10.17.2절).
void CompilerSortStatics(const plume_compiler_detail::PlumeScriptTranslator& translator,
                         Array<PlumeStaticVariableWrite>& writes) noexcept {
    for (usize index = 1; index < writes.Size(); ++index) {
        const PlumeStaticVariableWrite key = writes[index];
        NameLease keyLease;
        const StringView keyText = translator.NameText(key.name, keyLease);
        usize slot = index;
        while (slot > 0) {
            NameLease lease;
            if (StringView::CompareBytes(translator.NameText(writes[slot - 1].name, lease),
                                         keyText) <= 0) {
                break;
            }

            writes[slot] = writes[slot - 1];
            --slot;
        }

        writes[slot] = key;
    }
}

// 미룬 갱신 읽기를 이름 글 순(byte 순)으로 정렬한다(6.12.13절 PU4f1b).
void CompilerSortMissing(const plume_compiler_detail::PlumeScriptTranslator& translator,
                         Array<PlumeMissingAttribute>& missing) noexcept {
    for (usize index = 1; index < missing.Size(); ++index) {
        usize slot = index;
        while (slot > 0) {
            NameLease leftLease;
            NameLease rightLease;
            if (StringView::CompareBytes(translator.NameText(missing[slot - 1].name, leftLease),
                                         translator.NameText(missing[slot].name, rightLease)) <=
                0) {
                break;
            }

            PlumeMissingAttribute moved = Move(missing[slot]);
            missing[slot] = Move(missing[slot - 1]);
            missing[slot - 1] = Move(moved);
            --slot;
        }
    }
}

// 압축 저장 타입이 값 타입과 맞는가(06.12.11 PU4e2b — UE ConvertFloatToHalf 표).
bool CompilerStorageMatches(PlumeTypeId type, PlumeTypeId storage) noexcept {
    if (!storage.IsValid() || storage == type) {
        return true;
    }

    if (storage == PlumeTypes::Half) {
        return type == PlumeTypes::Float;
    }

    if (storage == PlumeTypes::HalfVec2) {
        return type == PlumeTypes::Vec2;
    }

    if (storage == PlumeTypes::HalfVec3) {
        return type == PlumeTypes::Vec3;
    }

    return storage == PlumeTypes::HalfVec4 &&
           (type == PlumeTypes::Vec4 || type == PlumeTypes::Color || type == PlumeTypes::Quat);
}

// attributes 순서로 layout을 만든다(열은 저장 타입). 잘못된 속성(빈 이름·데이터셋 타입 아님·중복·
// 맞지 않는 저장 타입)은 메시지다.
Result<bool> CompilerBuildLayout(const plume_compiler_detail::PlumeScriptTranslator& translator,
                                 Span<const PlumeScriptAttribute> attributes,
                                 PlumeDataSetLayout& layout, PlumeScriptRole role,
                                 PlumeCompiledScript& result) noexcept {
    for (const PlumeScriptAttribute& attribute : attributes) {
        NameLease lease;
        const StringView text = translator.NameText(attribute.name, lease);
        if (!CompilerStorageMatches(attribute.type, attribute.storageType)) {
            if (!CompilerAddMessage(result, PlumeCompileMessageCode::UnsupportedType, text, role)) {
                return Result<bool>::Failure(ErrorCode::OutOfMemory);
            }

            return Result<bool>::Success(false);
        }

        auto added = layout.AddVariable(
            text, attribute.storageType.IsValid() ? attribute.storageType : attribute.type);
        if (added) {
            continue;
        }

        if (added.Error() == ErrorCode::OutOfMemory) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }

        const PlumeCompileMessageCode code = added.Error() == ErrorCode::AlreadyExists
                                                 ? PlumeCompileMessageCode::TypeMismatch
                                                 : PlumeCompileMessageCode::UnsupportedType;
        if (!CompilerAddMessage(result, code, text, role)) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }

        return Result<bool>::Success(false);
    }

    return Result<bool>::Success(true);
}

// 요청 속성 뒤에 translator가 새로 쓴 속성을 이름 순으로 붙여 out에 둔다. 메모리가 모자라면
// false다.
bool CompilerMergeWritten(const plume_compiler_detail::PlumeScriptTranslator& translator,
                          Span<const PlumeScriptAttribute> requested,
                          Array<PlumeScriptAttribute>& out) noexcept {
    Array<Name> added(out.GetAllocator());
    for (const PlumeScriptAttribute& written : translator.Written()) {
        bool known = false;
        for (const PlumeScriptAttribute& attribute : requested) {
            known = known || attribute.name == written.name;
        }

        if (!known && !added.TryPushBack(written.name)) {
            return false;
        }
    }

    CompilerSortNames(translator, added);
    out.Clear();
    if (!out.TryAppend(requested)) {
        return false;
    }

    for (const Name name : added) {
        for (const PlumeScriptAttribute& written : translator.Written()) {
            if (written.name == name && !out.TryPushBack(written)) {
                return false;
            }
        }
    }

    return true;
}

// 모으기 번역에서 코드가 모른 맵 이름 하나라도 모은 표나 다음 속성(attributes)에 생겼는가.
bool CompilerLearned(const plume_compiler_detail::PlumeScriptTranslator& collect,
                     Span<const PlumeScriptAttribute> attributes) noexcept {
    for (const Name unknown : collect.CodeUnknownNames()) {
        if (collect.Gathered().Find(unknown) != nullptr) {
            return true;
        }

        for (const PlumeScriptAttribute& attribute : attributes) {
            if (attribute.name == unknown) {
                return true;
            }
        }
    }

    return false;
}

} // namespace

Result<PlumeCompiledScript> CompilePlumeScript(const PlumeScriptCompileRequest& request) noexcept {
    using Out = Result<PlumeCompiledScript>;
    Allocator& allocator = detail::PlumeCompilerAllocator();
    PlumeCompiledScript result;
    result.role = request.role;
    // 입자 생성·갱신·처리기(08.21.3절)와 시스템·이미터 생성·갱신이다(06.12.11 PU4e1 — 나머지는
    // PUD84).
    const bool instance = CompilerIsInstanceRole(request.role);
    // link 문맥은 그 쪽 입자 단계만이다(Spawn은 생성, Update는 갱신 — 08.18.3절).
    const bool linkMismatch = (request.spawnLink == PlumeSpawnLink::Spawn &&
                               request.role != PlumeScriptRole::ParticleSpawn) ||
                              (request.spawnLink == PlumeSpawnLink::Update &&
                               request.role != PlumeScriptRole::ParticleUpdate);
    const bool simStage = request.role == PlumeScriptRole::ParticleSimulationStage;
    if ((request.role != PlumeScriptRole::ParticleSpawn &&
         request.role != PlumeScriptRole::ParticleUpdate &&
         request.role != PlumeScriptRole::ParticleEvent && !simStage && !instance) ||
        linkMismatch) {
        if (!CompilerAddMessage(result, PlumeCompileMessageCode::UnsupportedRole, StringView(),
                                request.role)) {
            return Out::Failure(ErrorCode::OutOfMemory);
        }

        return Out::Success(Move(result));
    }

    // 시뮬레이션 단계는 GPU에서만 돈다(UE 5.8도 CPU 단계 없음 — 시스템 검사가 먼저 막으므로 직접
    // 부른 경우만, 08.32.6절 PUD501). 원천 enum 밖은 요청 결함이다.
    if (simStage && (request.target != PlumeSimTarget::Gpu ||
                     request.stageSource > PlumeIterationSource::DirectSet)) {
        const PlumeCompileMessageCode code = request.target != PlumeSimTarget::Gpu
                                                 ? PlumeCompileMessageCode::UnsupportedTarget
                                                 : PlumeCompileMessageCode::InvalidNodeProperties;
        if (!CompilerAddMessage(result, code, StringView(), request.role)) {
            return Out::Failure(ErrorCode::OutOfMemory);
        }

        return Out::Success(Move(result));
    }

    bool emittersValid = true;
    if (!CompilerCheckEmitters(request, result, emittersValid)) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    if (!emittersValid) {
        return Out::Success(Move(result));
    }

    // 입자 단계는 GPU 대상도 같은 IR로 번역한다(GPU kernel은 시스템 합성이 그 IR로 만든다 —
    // Docs/Design/Plume/08-Simulation/08.27-Pu9b1GpuCompileFormat.ko.md 8.27.1절 2항). 대상은 포트
    // 함수 대상 검사(PortFunctionTargetUnsupported)가 본다. 시스템·이미터 단계는 늘 CPU다(UE 시스템
    // 스크립트 — 시스템 합성이 CPU로 요청한다).

    // 모으기 번역: 쓰는 속성과 모은 표를 모은다(메시지는 버린다). 코드 노드가 모른 맵 이름이
    // 모은 표나 쓴 속성에 생기면 그 표와 속성으로 다시 모은다(낮추는 차례에 매이지 않는다 —
    // 6.12.9절 PU4d4c1). 아는 이름 수가 늘 때만 다시 하므로 끝난다.
    Array<PlumeScriptAttribute> attributes(allocator);
    if (!attributes.TryAppend(request.attributes)) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    plume_compiler_detail::FrontGatheredTable gathered(allocator);
    // 마지막 모으기 번역이 걸은 맵 히스토리 표다(호출 입구 평가 — 06.12.17 PU4f2d1b).
    plume_compiler_detail::FrontEntryTable history(allocator);
    usize mostKnown = 0;
    while (true) {
        plume_compiler_detail::PlumeScriptTranslator collect(request, allocator, true);
        if (!collect.SetGathered(gathered)) {
            return Out::Failure(ErrorCode::OutOfMemory);
        }

        PlumeDataSetLayout collectLayout;
        auto collectBuilt =
            CompilerBuildLayout(collect, attributes.View(), collectLayout, request.role, result);
        if (!collectBuilt) {
            return Out::Failure(collectBuilt.Error());
        }

        if (!collectBuilt.Value()) {
            return Out::Success(Move(result));
        }

        if (auto translated = collect.Translate(collectLayout, attributes.View()); !translated) {
            return Out::Failure(translated.Error());
        }

        Array<PlumeScriptAttribute> merged(allocator);
        if (!CompilerMergeWritten(collect, request.attributes, merged) ||
            !gathered.CopyFrom(collect.Gathered()) || !history.CopyFrom(collect.History())) {
            return Out::Failure(ErrorCode::OutOfMemory);
        }

        attributes = Move(merged);
        const usize known = gathered.Size() + attributes.Size();
        const bool again = CompilerLearned(collect, attributes.View()) && known > mostKnown;
        mostKnown = known > mostKnown ? known : mostKnown;
        if (!again) {
            break;
        }
    }

    // 마지막 번역이 결과다(모은 표를 받는다).
    plume_compiler_detail::PlumeScriptTranslator translator(request, allocator, false);
    if (!translator.SetGathered(gathered) || !translator.SetHistory(history)) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    PlumeDataSetLayout layout;
    auto built = CompilerBuildLayout(translator, attributes.View(), layout, request.role, result);
    if (!built) {
        return Out::Failure(built.Error());
    }

    if (!built.Value()) {
        return Out::Success(Move(result));
    }

    if (auto translated = translator.Translate(layout, attributes.View()); !translated) {
        return Out::Failure(translated.Error());
    }

    // layout 밖 속성 쓰기는 커밋되지 않는다(모으기가 모두 모았어야 한다 — 조용히 버리지 않는다).
    for (const PlumeScriptAttribute& written : translator.Written()) {
        bool known = false;
        for (const PlumeScriptAttribute& attribute : attributes) {
            known = known || attribute.name == written.name;
        }

        if (!known) {
            NameLease lease;
            translator.Report(PlumeCompileMessageCode::InternalError, request.outputNode, Name(),
                              translator.NameText(written.name, lease));
        }
    }

    if (!translator.HasErrors()) {
        auto script = translator.Builder().Finish();
        if (!script) {
            if (script.Error() == ErrorCode::OutOfMemory) {
                return Out::Failure(ErrorCode::OutOfMemory);
            }

            translator.Report(CompilerFailureCode(script.Error()), request.outputNode, Name(),
                              "IR builder");
        } else if (request.optimize &&
                   !CompilerOptimize(translator, request, script.Value(), result.optimizeStats)) {
            return Out::Failure(ErrorCode::OutOfMemory);
        } else if (!translator.HasErrors()) {
            auto vm = CompilePlumeIrToVm(script.Value());
            if (!vm) {
                if (vm.Error() == ErrorCode::OutOfMemory) {
                    return Out::Failure(ErrorCode::OutOfMemory);
                }

                translator.Report(CompilerFailureCode(vm.Error()), request.outputNode, Name(),
                                  "VM backend");
            } else {
                result.ir = Move(script.Value());
                result.vm = Move(vm.Value());
            }
        }
    }

    result.succeeded = !translator.HasErrors();
    result.writesAlive = translator.WritesAlive();
    result.messages = Move(translator.Messages());
    result.uniforms = Move(translator.Uniforms());
    result.linkSlots = Move(translator.LinkSlots());
    result.parameters = Move(translator.Parameters());
    result.eventsWritten = Move(translator.EventsWritten());
    result.eventsRead = Move(translator.EventsRead());
    result.particleLayout = Move(layout);
    if (!result.attributesRead.TryAppend(translator.Read())) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    for (const PlumeScriptAttribute& written : translator.Written()) {
        if (!result.attributesWritten.TryPushBack(written.name)) {
            return Out::Failure(ErrorCode::OutOfMemory);
        }
    }

    if (!result.attributesChainWritten.TryAppend(translator.ChainWritten())) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    CompilerSortNames(translator, result.attributesRead);
    CompilerSortNames(translator, result.attributesWritten);
    CompilerSortNames(translator, result.attributesChainWritten);
    result.compileTags = Move(translator.CompileTags());
    result.compileTagsEditorOnly = Move(translator.CompileTagsEditorOnly());
    result.compileTagsErased = Move(translator.CompileTagsErased());
    result.compileTagsEditorOnlyErased = Move(translator.CompileTagsEditorOnlyErased());
    result.attributesMissing = Move(translator.Missing());
    CompilerSortMissing(translator, result.attributesMissing);
    result.staticVariablesWritten = Move(translator.StaticWritten());
    CompilerSortStatics(translator, result.staticVariablesWritten);
    // 포트·선언 테이블은 성공한 결과만 담는다(ir·vm과 같다 — 9.8.6절 불변식).
    if (result.succeeded) {
        result.ports = Move(translator.Ports());
        result.externals = Move(translator.Externals());
    }

    return Out::Success(Move(result));
}

} // namespace rocks
