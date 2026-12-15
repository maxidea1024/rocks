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

    // 처음 번역: 요청 속성만으로 쓰는 속성을 모은다(메시지는 버린다).
    plume_compiler_detail::PlumeScriptTranslator collect(request, allocator, true);
    PlumeDataSetLayout firstLayout;
    auto firstBuilt = CompilerBuildLayout(collect, request.attributes, firstLayout, result);
    if (!firstBuilt) {
        return Out::Failure(firstBuilt.Error());
    }

    if (!firstBuilt.Value()) {
        return Out::Success(Move(result));
    }

    if (auto translated = collect.Translate(firstLayout, request.attributes); !translated) {
        return Out::Failure(translated.Error());
    }

    // 새 속성은 이름 순으로 요청 속성 뒤에 붙인다.
    Array<Name> added(allocator);
    for (const PlumeScriptAttribute& written : collect.Written()) {
        bool known = false;
        for (const PlumeScriptAttribute& attribute : request.attributes) {
            known = known || attribute.name == written.name;
        }

        if (!known && !added.TryPushBack(written.name)) {
            return Out::Failure(ErrorCode::OutOfMemory);
        }
    }

    CompilerSortNames(collect, added);
    Array<PlumeScriptAttribute> attributes(allocator);
    if (!attributes.TryAppend(request.attributes)) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    for (const Name name : added) {
        for (const PlumeScriptAttribute& written : collect.Written()) {
            if (written.name == name && !attributes.TryPushBack(written)) {
                return Out::Failure(ErrorCode::OutOfMemory);
            }
        }
    }

    // 두 번째 번역이 결과다.
    plume_compiler_detail::PlumeScriptTranslator translator(request, allocator, false);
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
