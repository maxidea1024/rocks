#include "PlumeCompilerAllocator.h"
#include "PlumeScriptTranslator.h"

#include <Core/Move.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeCompiler/PlumeIrOptimize.h>
#include <PlumeCompiler/PlumeScriptCompiler.h>
#include <PlumeCompiler/PlumeVmBackend.h>

// 단계 스크립트 컴파일 입구다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.4절).
namespace rocks {

namespace {

bool CompilerAddMessage(PlumeCompiledScript& result, PlumeCompileMessageCode code,
                        StringView subject) noexcept {
    PlumeCompileMessage message(detail::PlumeCompilerAllocator());
    message.severity = PlumeCompileMessageSeverity(code);
    message.code = code;
    return message.subject.TryAppend(subject) && result.messages.TryPushBack(Move(message));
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

// attributes 순서로 layout을 만든다. 잘못된 속성(빈 이름·데이터셋 타입 아님·중복)은 메시지다.
Result<bool> CompilerBuildLayout(const plume_compiler_detail::PlumeScriptTranslator& translator,
                                 Span<const PlumeScriptAttribute> attributes,
                                 PlumeDataSetLayout& layout, PlumeCompiledScript& result) noexcept {
    for (const PlumeScriptAttribute& attribute : attributes) {
        NameLease lease;
        const StringView text = translator.NameText(attribute.name, lease);
        auto added = layout.AddVariable(text, attribute.type);
        if (added) {
            continue;
        }

        if (added.Error() == ErrorCode::OutOfMemory) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }

        const PlumeCompileMessageCode code = added.Error() == ErrorCode::AlreadyExists
                                                 ? PlumeCompileMessageCode::TypeMismatch
                                                 : PlumeCompileMessageCode::UnsupportedType;
        if (!CompilerAddMessage(result, code, text)) {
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

PlumeCompiledScript::PlumeCompiledScript() noexcept
    : uniforms(detail::PlumeCompilerAllocator()), attributesRead(detail::PlumeCompilerAllocator()),
      attributesWritten(detail::PlumeCompilerAllocator()),
      messages(detail::PlumeCompilerAllocator()) {
}

Result<PlumeCompiledScript> CompilePlumeScript(const PlumeScriptCompileRequest& request) noexcept {
    using Out = Result<PlumeCompiledScript>;
    Allocator& allocator = detail::PlumeCompilerAllocator();
    PlumeCompiledScript result;
    if (request.role != PlumeScriptRole::ParticleSpawn &&
        request.role != PlumeScriptRole::ParticleUpdate) {
        if (!CompilerAddMessage(result, PlumeCompileMessageCode::UnsupportedRole, StringView())) {
            return Out::Failure(ErrorCode::OutOfMemory);
        }

        return Out::Success(Move(result));
    }

    if (request.target != PlumeSimTarget::Cpu) {
        if (!CompilerAddMessage(result, PlumeCompileMessageCode::UnsupportedTarget, StringView())) {
            return Out::Failure(ErrorCode::OutOfMemory);
        }

        return Out::Success(Move(result));
    }

    // 모으기 번역: 쓰는 속성과 모은 표를 모은다(메시지는 버린다). 코드 노드가 모른 맵 이름이
    // 모은 표나 쓴 속성에 생기면 그 표와 속성으로 다시 모은다(낮추는 차례에 매이지 않는다 —
    // 6.12.9절 PU4d4c1). 아는 이름 수가 늘 때만 다시 하므로 끝난다.
    Array<PlumeScriptAttribute> attributes(allocator);
    if (!attributes.TryAppend(request.attributes)) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    plume_compiler_detail::FrontGatheredTable gathered(allocator);
    usize mostKnown = 0;
    while (true) {
        plume_compiler_detail::PlumeScriptTranslator collect(request, allocator, true);
        if (!collect.SetGathered(gathered)) {
            return Out::Failure(ErrorCode::OutOfMemory);
        }

        PlumeDataSetLayout collectLayout;
        auto collectBuilt = CompilerBuildLayout(collect, attributes.View(), collectLayout, result);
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
            !gathered.CopyFrom(collect.Gathered())) {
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
    if (!translator.SetGathered(gathered)) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    PlumeDataSetLayout layout;
    auto built = CompilerBuildLayout(translator, attributes.View(), layout, result);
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
    result.messages = Move(translator.Messages());
    result.uniforms = Move(translator.Uniforms());
    result.particleLayout = Move(layout);
    if (!result.attributesRead.TryAppend(translator.Read())) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    for (const PlumeScriptAttribute& written : translator.Written()) {
        if (!result.attributesWritten.TryPushBack(written.name)) {
            return Out::Failure(ErrorCode::OutOfMemory);
        }
    }

    CompilerSortNames(translator, result.attributesRead);
    CompilerSortNames(translator, result.attributesWritten);
    return Out::Success(Move(result));
}

} // namespace rocks
