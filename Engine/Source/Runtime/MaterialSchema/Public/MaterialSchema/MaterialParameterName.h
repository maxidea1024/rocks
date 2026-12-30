#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>

namespace rocks::nodegraph {

class GraphReadView;

} // namespace rocks::nodegraph

namespace rocks::material {

class MaterialNodeCatalog;

// 종류가 type인 새 파라미터 노드의, 문서에서 겹치지 않는 이름을 out에 둔다(먼저 비운다 — UE
// ValidateParameterName). base가 비었으면 그 종류의 기본 이름이다. 겹치면 "_1"·"_2"…를 붙인다.
// taken은 아직 문서에 없지만 함께 만드는 노드의 이름이다.
//
// 사용 예(핀 이름으로 파라미터 만들기):
//   StringBuilder<> name(allocator);
//   if (auto made = MakeMaterialParameterName(view, catalog, "Material.ScalarParameter",
//                                             "Metallic", {}, allocator, name); !made) { ... }
//
// 오류: type이 카탈로그의 파라미터 종류가 아니면 InvalidArgument, 속성을 읽지 못하는 노드가 있으면
// 그 오류, 할당 실패.
ROCKS_MATERIALSCHEMA_API Result<void>
MakeMaterialParameterName(const nodegraph::GraphReadView& view, const MaterialNodeCatalog& catalog,
                          StringView type, StringView base, Span<const String> taken,
                          Allocator& allocator, StringBuilder<>& out) noexcept;

} // namespace rocks::material
