#include "ScriptProgramClasses.h"

#include <Core/Text/StringBuilder.h>
#include <Object/ClassRefText.h>
#include <Object/TypeRegistry.h>
#include <ScriptGame/ScriptProgram.h>
#include <ScriptRuntime/ScriptToolName.h>
#include <SparksVm/Bytecode.h>

namespace rocks {

namespace {

// 도구 이름 하나의 inline 크기다.
constexpr usize ProgramClassNameBytes = 128;

TypeId ProgramTypeId(const sparks::BytecodeStableId& id) noexcept {
    return TypeId{id.high, id.low};
}

// type이 프로그램의 클래스면 그 표 항목이다(없으면 null).
const sparks::BytecodeClass* FindProgramType(const ScriptProgram& program, TypeId type) noexcept {
    for (const sparks::BytecodeModule* module : program.Modules()) {
        for (const sparks::BytecodeClass& declared : module->classes) {
            if (!declared.id.IsZero() && ProgramTypeId(declared.id) == type) {
                return &declared;
            }
        }
    }

    return nullptr;
}

// 도구 이름이 name인 클래스를 out에 둔다(없으면 null). 오류: 할당 실패.
Result<void> FindProgramName(Allocator& allocator, const ScriptProgram& program, StringView name,
                             const sparks::BytecodeClass*& out) noexcept {
    StringBuilder<ProgramClassNameBytes> toolName(allocator);
    for (const sparks::BytecodeModule* module : program.Modules()) {
        const StringView path =
            module->path == sparks::NoBytecodeIndex ? StringView() : module->String(module->path);
        for (const sparks::BytecodeClass& declared : module->classes) {
            if (declared.id.IsZero()) {
                continue;
            }

            toolName.Clear();
            AppendScriptToolName(toolName, path, module->String(declared.name));
            if (toolName.HasFailed()) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            if (toolName.View() == name) {
                out = &declared;
                return Result<void>::Success();
            }
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<TypeId> FindScriptProgramClass(Allocator& allocator, const ScriptProgram& program,
                                      TypeRegistry& types, StringView text, TypeId base,
                                      ClassReferenceTextFailure& why) noexcept {
    why = ClassReferenceTextFailure::None;
    const sparks::BytecodeClass* found = nullptr;
    TypeId id{};
    if (ParseClassTypeIdText(text, id)) {
        found = FindProgramType(program, id);
    } else if (auto named = FindProgramName(allocator, program, text, found); !named) {
        return Result<TypeId>::Failure(named.Error());
    }

    if (found == nullptr) {
        why = ClassReferenceTextFailure::UnknownClass;
        return Result<TypeId>::Failure(ErrorCode::NotFound);
    }

    // 기반이 같은 프로그램에 없으면 엔진 타입이다. 표를 다 돌 만큼만 따라간다(기반이 돌아오는
    // 깨진 프로그램에서도 끝난다).
    id = ProgramTypeId(found->id);
    usize left = 0;
    for (const sparks::BytecodeModule* module : program.Modules()) {
        left += module->classes.Size();
    }

    TypeId engineBase{};
    for (const sparks::BytecodeClass* at = found; at != nullptr && left > 0; --left) {
        engineBase = ProgramTypeId(at->baseId);
        at = at->baseId.IsZero() ? nullptr : FindProgramType(program, engineBase);
    }

    if (engineBase != TypeId{}) {
        auto derived = types.IsA(engineBase, base);
        if (!derived && derived.Error() != ErrorCode::NotFound) {
            return Result<TypeId>::Failure(derived.Error());
        }

        if (derived && derived.Value()) {
            return Result<TypeId>::Success(id);
        }
    }

    why = ClassReferenceTextFailure::NotDerived;
    return Result<TypeId>::Failure(ErrorCode::InvalidArgument);
}

} // namespace rocks
