#include <PlumeCompiler/PlumeCompileVariables.h>

#include "PlumeCompilerAllocator.h"
#include "PlumeCompilerLog.h"

#include <Plume/PlumeTypeRegistry.h>

namespace rocks {

namespace {

// 변수 하나의 타입이다. 모르면 NotFound와 Error 로그다.
Result<PlumeTypeId> CompileVariableType(NamePool& names,
                                        const PlumeScriptVariable& variable) noexcept {
    auto typeLease = names.Acquire(variable.type);
    if (!typeLease) {
        return Result<PlumeTypeId>::Failure(typeLease.Error());
    }

    auto found = PlumeTypeRegistry::Find(typeLease.Value().View());
    if (found) {
        return found;
    }

    auto nameLease = names.Acquire(variable.name);
    Log::Error(LogPlumeCompiler, "Plume script variable {Name} has unknown type {Type}",
               nameLease ? nameLease.Value().View() : StringView(), typeLease.Value().View());
    return Result<PlumeTypeId>::Failure(ErrorCode::NotFound);
}

} // namespace

Result<void> BuildPlumeCompileVariables(NamePool& names, Span<const PlumeScriptVariable> source,
                                        Array<PlumeCompileVariable>& out) noexcept {
    // 타입을 모두 푼 뒤에 out을 바꾼다(실패하면 out은 그대로다).
    Array<PlumeCompileVariable> built(detail::PlumeCompilerAllocator());
    for (const PlumeScriptVariable& variable : source) {
        auto type = CompileVariableType(names, variable);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        if (!built.TryPushBack(PlumeCompileVariable{
                variable.name, type.Value(), variable.defaultMode, variable.defaultBinding})) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    // 확보한 용량 안에서만 옮기므로 지운 뒤에는 실패하지 않는다.
    if (!out.TryReserve(built.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    out.Clear();
    for (const PlumeCompileVariable& variable : built) {
        if (!out.TryPushBack(variable)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
