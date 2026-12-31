#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <Plume/PlumeMaterialStaticBoolParameter.h>
#include <PlumeSchema/PlumeStaticSwitchValue.h>

namespace rocks {

// 렌더러 static bool binding의 저장 값으로 static switch 정규 목록을 out에 만든다(out은 먼저
// 비운다 — Docs/Design/Plume/10-Renderers/10.19-Pu6dMaterialContract.ko.md 10.19.5절 "값 정하기"의
// 저장 쪽). 시스템 저장 태그 hook이 레시피를 내고, 시스템 쿠킹 처리기가 컴파일 값과 견준 뒤 같은
// 레시피를 다시 만든다.
// - binding 차례로 값을 정한다: staticValue가 있으면 그 값(상수 모드), 없고 staticVariableName이
//   있으면 EditorOnly resolvedStaticValue(변수 모드 — plume-refresh-static-values가 채운다).
// - 값이 없거나(둘 다 없음, 변수 모드의 빈 칸) materialParameterName이 None이면 그 binding은
//   건너뛴다(쿠킹이 Warning을 남긴다).
// - 같은 이름은 나중 binding이 이기고, 이름 byte 순이다(PlumeCanonicalizeStaticSwitches).
//
// 사용 예:
//   Array<PlumeStaticSwitchValue> values(allocator);
//   usize bad = 0;
//   if (auto made = PlumeCollectSavedStaticSwitches(names, bindings, values, &bad); !made) { ... }
//   if (!values.IsEmpty()) { /* EncodePlumeStaticSwitchRecipe */ }
//
// 오류: 이름을 읽지 못함(Acquire 오류), 레시피에 쓸 수 없는 이름(PlumeStaticSwitchNameValid)
// InvalidArgument — badBinding이 있으면 그 binding 번호를 둔다, 할당 실패. 에디터 데이터 없는
// 빌드는 Unsupported다. 스레드: names를 쓸 수 있는 스레드.
ROCKS_PLUMESCHEMA_API Result<void> PlumeCollectSavedStaticSwitches(
    NamePool& names, Span<const PlumeMaterialStaticBoolParameter> bindings,
    Array<PlumeStaticSwitchValue>& out, usize* badBinding = nullptr) noexcept;

} // namespace rocks
