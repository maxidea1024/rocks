#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Meta/EditorMetadata.h>

// 타입 범주 목록 병합이다(Docs/Design/EditorMetadata 2.9절 — CU1d, UiToolkit 7.3 (e)). C++ 클래스는
// MetaCompiler가 생성 시점에 같은 규칙으로 병합한 목록을 TypeEditorMeta에 싣는다. 이 함수는 그
// 규칙을 실행 중에 쓰는 발급자(Sparks 클래스 — EditorMetadata 1.7절)를 위한 것이다. UE UHT
// UhtClass.cs MergeCategories·MergeShowCategories·PrioritizeCategories와 같은 규칙이다.
namespace rocks {

// 병합 결과다. meta의 목록 view는 같은 객체의 저장소를 가리키므로 결과를 옮기거나 복사하지 않는다
// (이동·복사 금지). 표시 문자열(displayName·category·help)과 선언 순서 목록(fieldOrder)은 own의
// view를 그대로 빌린다.
struct MergedTypeCategories {
    MergedTypeCategories() noexcept = default;
    MergedTypeCategories(const MergedTypeCategories&) = delete;
    MergedTypeCategories& operator=(const MergedTypeCategories&) = delete;

    TypeEditorMeta meta{};
    char hide[MaxCategoryListBytes]{};
    char show[MaxCategoryListBytes]{};
    char autoExpand[MaxCategoryListBytes]{};
    char autoCollapse[MaxCategoryListBytes]{};
    char prioritize[MaxCategoryListBytes]{};
};

// own(이 타입이 선언한 목록 — 병합 전)을 parent(기반 클래스의 병합된 블록, 없으면 null)와 병합해
// out에 쓴다. 규칙(EditorMetadata 2.9절):
//   - hide = own 숨김 뒤에 부모 숨김(중복 없이). own 보임 항목이 그 안에 있으면 지운다.
//   - show = 부모 보임에서 시작해, own 보임 중 숨김에 없고 상위 경로가 숨김에 있는 것을 더한다.
//   - autoExpand·autoCollapse = own 목록에서 반대 own 목록 항목을 빼고, 부모 반대 목록에서도 own
//     항목을 뺀 뒤 부모 목록을 뒤에 붙인다.
//   - prioritize = own이 비었을 때만 부모 목록.
//   - NotPlaceable·CollapseCategories는 상속하고 HiddenInPicker·표시 문자열은 상속하지 않는다.
//     C++ 클래스는 CollapseCategories를 상속하지 않는다(MetaCompiler). 이 함수는 스크립트 클래스의
//     병합이라 UE CLASS_ScriptInherit처럼 잇는다.
//   - hiddenFields·multiLineFields(2.12절)는 parent 값을 그대로 쓴다. Sparks는 이 지정자를
//     받지 않는다. out은 parent 배열을 빌리므로 parent가 out보다 오래 살아야 한다. own에 두 목록이
//     있으면 InvalidArgument다.
// 지울 때 남은 항목 순서는 유지한다.
//
// 중복은 하나로 합친다(UE는 이전 UHT 호환으로 중복을 남겨 보임 하나가 사본 하나만 지운다).
//
// 오류: own·parent의 목록이 범주 목록 문법(';'로 이은 범주 경로, 빈 항목 없음)이 아니거나, own의
// 반대 목록(숨김·보임, 펼침·접힘)에 같은 항목이 있거나, own 보임 항목이 아무것도 다시 보이지 않으면
// (숨김에 없고 상위 경로도 숨겨지지 않음 — UE는 조용히 버린다) InvalidArgument, 병합한 목록이
// MaxCategoryListBytes를 넘으면 CapacityExceeded다. 실패하면 out은 정해지지 않는다.
//
// 사용 예:
//   MergedTypeCategories merged;
//   if (auto done = MergeTypeCategories(baseSchema.editor, declared, merged); !done) { ... }
//   schema.editor = &merged.meta;  // 등록이 깊게 복사한다
ROCKS_OBJECTRUNTIME_API Result<void> MergeTypeCategories(const TypeEditorMeta* parent,
                                                         const TypeEditorMeta& own,
                                                         MergedTypeCategories& out) noexcept;

// list(';'로 이은 범주 경로)에 path가 항목으로 있는지다(대소문자 구분 — 범주 경로는 정규형이다).
ROCKS_OBJECTRUNTIME_API bool CategoryListContains(Span<const char> list,
                                                  Span<const char> path) noexcept;

} // namespace rocks
