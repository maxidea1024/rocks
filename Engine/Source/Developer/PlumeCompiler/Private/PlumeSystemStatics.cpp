#include "PlumeSystemStatics.h"
#include "PlumeCompilerAllocator.h"

#include <Core/Move.h>
#include <Core/Text/Name.h>
#include <Plume/PlumeScriptRole.h>

namespace rocks::detail {

namespace {

// 생성과 다른 갱신 기록을 알린다(자리 없음 — 두 스크립트에 걸친 값이다).
Result<void> StaticsAddDiffer(PlumeCompiledSystem& result, StringView name) noexcept {
    PlumeCompileMessage message(PlumeCompilerAllocator());
    message.code = PlumeCompileMessageCode::StaticVariableScriptsDiffer;
    message.severity = PlumeCompileMessageSeverity(message.code);
    message.role = PlumeScriptRole::SystemUpdate;
    if (!message.subject.TryAppend(name) || !result.messages.TryPushBack(Move(message))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

// 기록 하나를 합친다: 같은 이름(Name 비교 — pool 규칙)이 없으면 이름 글 사본으로 더하고, 있으면
// 갱신 기록이 덮는다(타입·값이 다르면 알림).
Result<void> StaticsMerge(NamePool& names, PlumeCompiledSystem& result,
                          const PlumeStaticVariableWrite& write, bool update) noexcept {
    auto lease = names.Acquire(write.name);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    const StringView text = lease.Value().View();
    for (PlumeCompiledStaticVariable& merged : result.staticVariables) {
        if (!NameTextEquals(merged.name.View(), text)) {
            continue;
        }

        if (update && (merged.type != write.type || merged.value != write.value)) {
            if (auto added = StaticsAddDiffer(result, text); !added) {
                return added;
            }

            merged.type = write.type;
            merged.value = write.value;
            merged.scriptsDiffer = true;
        }

        return Result<void>::Success();
    }

    PlumeCompiledStaticVariable variable(PlumeCompilerAllocator());
    variable.type = write.type;
    variable.value = write.value;
    if (!variable.name.TryAppend(text) || !result.staticVariables.TryPushBack(Move(variable))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

// 이름 글의 ASCII 대소문자 무시 순으로 끼워 넣는다.
void StaticsSort(Array<PlumeCompiledStaticVariable>& variables) noexcept {
    for (usize index = 1; index < variables.Size(); ++index) {
        PlumeCompiledStaticVariable key(Move(variables[index]));
        usize slot = index;
        while (slot > 0 &&
               CompareIgnoringAsciiCase(variables[slot - 1].name.View(), key.name.View()) > 0) {
            variables[slot] = Move(variables[slot - 1]);
            --slot;
        }

        variables[slot] = Move(key);
    }
}

} // namespace

Result<void> PlumeComposeStaticVariables(NamePool& names, PlumeCompiledSystem& result) noexcept {
    result.staticVariables.Clear();
    for (const PlumeStaticVariableWrite& spawn : result.systemSpawn.staticVariablesWritten) {
        if (auto merged = StaticsMerge(names, result, spawn, false); !merged) {
            return merged;
        }
    }

    for (const PlumeStaticVariableWrite& update : result.systemUpdate.staticVariablesWritten) {
        if (auto merged = StaticsMerge(names, result, update, true); !merged) {
            return merged;
        }
    }

    StaticsSort(result.staticVariables);
    return Result<void>::Success();
}

} // namespace rocks::detail
