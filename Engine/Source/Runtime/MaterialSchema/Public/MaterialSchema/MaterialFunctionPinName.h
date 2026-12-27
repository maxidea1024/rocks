#pragma once

#include <Base/Guid.h>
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

// 함수의 입력이나 출력 노드의 이름을 적는 속성 필드다("inputName"·"outputName"). 그 종류가
// 아니면 빈 글이다.
ROCKS_MATERIALSCHEMA_API StringView MaterialFunctionPinNameField(StringView type) noexcept;

// type(함수 입력·함수 출력·레이어 출력) 노드의 겹치지 않는 이름을 out에 둔다(먼저 비운다). 입력은
// 입력끼리, 출력은 출력끼리 견준다(UE UMaterialExpressionFunctionInput::ValidateName). base가
// 겹치면 뒤에 번호를 붙이고("In_1"), 비었으면 그 종류의 처음 이름으로 본다. node는 이름을 받을
// 노드라 견주지 않는다(문서에 없으면 빈 Guid). taken은 함께 피할 이름이다.
//
// 사용 예(이름을 고친 입력 노드):
//   StringBuilder<> name(allocator);
//   if (auto made = MakeMaterialFunctionPinName(view, catalog, MaterialFunctionInputNodeTypeName,
//                                               "Roughness", node.id, {}, allocator, name);
//       !made) { return made; }
//
// 오류: 함수 핀의 종류가 아니거나 등록되지 않은 종류 InvalidArgument, 할당 실패.
ROCKS_MATERIALSCHEMA_API Result<void>
MakeMaterialFunctionPinName(const nodegraph::GraphReadView& view,
                            const MaterialNodeCatalog& catalog, StringView type, StringView base,
                            Guid node, Span<const String> taken, Allocator& allocator,
                            StringBuilder<>& out) noexcept;

} // namespace rocks::material
