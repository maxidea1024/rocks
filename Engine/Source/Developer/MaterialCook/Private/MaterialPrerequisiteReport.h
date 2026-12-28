#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Material/MaterialPrerequisiteCheck.h>

namespace rocks {

struct CookContext;

} // namespace rocks

namespace rocks::detail {

// 아직 효과가 없는 속성에 값이 있으면 영어 Log로 남긴다(Docs/Design/MaterialSystem 12.8절 개정
// 208). uses는 CollectUsedPrerequisites의 결과다.
//
// 쿠킹(cooking = true)이면 속성은 오류이고 파라미터 override 목록은 경고다. 편집기의 셰이더 다시
// 만들기(false)는 모두 경고다. 경고는 context.warnings에도 넣는다.
//
// 반환: 쿠킹을 멈춰야 하면 true다. 호출자가 MaterialTranslationFailed(detail =
// PrerequisiteMissing)로 실패시킨다. 오류: 할당 실패.
Result<bool> ReportMaterialPrerequisites(CookContext& context,
                                         Span<const MaterialPrerequisiteUse> uses,
                                         bool cooking) noexcept;

} // namespace rocks::detail

#endif // ROCKS_WITH_EDITOR_DATA
