#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <SparksVm/Bytecode.h>

// 묶음 모듈 사이의 모듈 단위 타입 의존과 등록 순서다(Docs/Design/ScriptRuntime/34-EI6e.ko.md
// 32.92절 e-D8). runtime의 등록 기록은 모듈마다 이어진 범위라 모듈을 섞어 등록하지 않는다 — 그래서
// 타입이 필요한 모듈이 먼저 오는 모듈 순서를 정한다.
namespace rocks::detail {

// 모듈 dependent의 타입 dependentType이 모듈 needed의 타입 neededType을 쓴다는 증거 하나다(모듈
// 쌍마다 처음 본 것).
struct ScriptModuleTypeEdge {
    uint32 dependent = 0;
    uint32 needed = 0;
    StringView dependentType;
    StringView neededType;
};

// modules 사이 타입 의존을 모은다. 의존은 기반 클래스(`baseName`의 `<경로>:` 접두), 값 필드·
// struct 멤버의 대상(`targetId`·`valueTargetId`가 다른 모듈이 선언한 struct·enum), 소유 component
// 대상(`BytecodeFieldSubobject` 필드의 `targetId`가 다른 모듈 클래스)이다. 객체 참조와
// `Class<T>`는 의존이 아니다. matrix는 modules.Size()² 칸이고 [a * count + b]가 a → b 증거 번호
// + 1(없으면 0)이다. 발급 대기(0) ID는 보지 않는다(그 타입은 등록되지 않는다). 실패: 할당 실패
// OutOfMemory.
Result<void> CollectScriptModuleTypeEdges(Span<const sparks::BytecodeModule* const> modules,
                                          Array<ScriptModuleTypeEdge>& edges,
                                          Array<uint32>& matrix) noexcept;

// modules의 등록 순서(모듈 번호)다: 의존이 허락하는 한 목록 순서가 앞인 모듈이 먼저인 안정 위상
// 정렬이다(같은 입력이면 늘 같은 순서 — 공유 사슬의 runtime이 같은 순서로 등록한다). 모듈 단위
// 의존이 순환하면 Unsupported와 reason(순환의 모듈마다 증거 하나)이다. 실패: 할당 실패
// OutOfMemory.
Result<void> OrderScriptModuleGroup(Span<const sparks::BytecodeModule* const> modules,
                                    Array<uint32>& order, StringBuilderBase& reason) noexcept;

// reload 뒤 등록 순서다(32.92절 e-D8): table은 남는 등록 모듈의 새 revision(runtime 표 순), added는
// 추가 모듈(요청 순)이다. 남는 모듈은 표 순서를 바꿀 수 없으므로(R2 재등록은 제자리) 표 앞 모듈이
// 뒤 모듈(남는 모듈이나 추가 모듈)의 타입을 쓰게 되면 Unsupported와 reason이다. addedOrder는 added
// 번호의 등록 순서(안정 위상 정렬)다. 실패: 모듈 단위 순환 Unsupported(순환 문장), 순서 바뀜
// Unsupported, 할당 실패 OutOfMemory.
Result<void> OrderScriptReloadModules(Span<const sparks::BytecodeModule* const> table,
                                      Span<const sparks::BytecodeModule* const> added,
                                      Array<uint32>& addedOrder,
                                      StringBuilderBase& reason) noexcept;

// 모듈의 경로 문자열이다(없으면 "(no path)").
StringView ScriptModuleOrderPath(const sparks::BytecodeModule& module) noexcept;

} // namespace rocks::detail
