#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>

// 새 노드의 겹치지 않는 이름이다(Docs/Design/NodeGraph 7장 — 머티리얼 파라미터와 사운드 그래프
// 입력·출력·변수가 같은 규칙을 쓴다). 견주기는 ASCII 대소문자를 가리지 않는다(UE FName 같음 —
// "param"과 "Param"은 겹친다).
//
// 사용 예(도메인 WriteNewNodeProperties):
//   Array<String> names(allocator);          // 문서 노드가 쓰는 이름
//   StringBuilder<> name(allocator);
//   if (auto made = MakeUniqueNodeName(names.View(), "Param", name); !made) { return made; }
//   writer.WriteText("parameterName", name.View());
namespace rocks::nodegraph {

// names 가운데 name과 겹치는 것이 있는지다.
ROCKS_NODEGRAPH_API bool IsNodeNameTaken(Span<const String> names, StringView name) noexcept;

// base가 겹치지 않으면 base, 겹치면 "base_1"·"base_2"…의 첫 빈 이름을 out에 둔다(먼저 비운다 —
// UE는 FName 번호 2부터 붙이며 "_1"로 보인다). 오류: 할당 실패.
ROCKS_NODEGRAPH_API Result<void> MakeUniqueNodeName(Span<const String> names, StringView base,
                                                    StringBuilder<>& out) noexcept;

} // namespace rocks::nodegraph
