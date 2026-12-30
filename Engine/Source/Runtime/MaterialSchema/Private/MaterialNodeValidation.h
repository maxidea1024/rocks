#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <MaterialSchema/MaterialCustomOutputKind.h>
#include <MaterialSchema/MaterialNodeDefinition.h>

// 노드 정의 검사다. MaterialNodeCatalog(도메인 등록부)와 MaterialNodeLibrary(모듈 노드)가 함께
// 쓴다.
namespace rocks::material::detail {

// NamePool 비교 규칙(ASCII 대소문자를 구분하지 않음)으로 같은가다.
bool SameNodeKey(StringView left, StringView right) noexcept;

// 정의 하나를 검사한다(MaterialNodeCatalog::Register의 정의 검사). 오류: InvalidArgument.
Result<void> ValidateNodeDefinition(const MaterialNodeDefinition& definition) noexcept;

// 모듈이 등록하는 사용자 출력 하나가 그 노드 정의와 맞는가다(지형 14.6.1절).
bool IsValidCustomOutput(const MaterialCustomOutputKind& kind,
                         const MaterialNodeDefinition& definition) noexcept;

} // namespace rocks::material::detail
