#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>

namespace rocks::nodegraph {

class GraphReadView;

} // namespace rocks::nodegraph

namespace rocks::material {

// 이름 있는 재경유의 선언 노드 하나다(UE UMaterialExpressionNamedRerouteDeclaration).
struct MaterialRerouteDeclaration {
    explicit MaterialRerouteDeclaration(Allocator& allocator) noexcept : name(allocator) {
    }

    Guid graph{};
    Guid node{};
    String name;
    // 선언과 사용 노드의 제목색이다.
    LinearColor color = LinearColor(1.0f, 1.0f, 1.0f, 1.0f);
};

// 문서의 모든 그래프에서 선언을 문서 순서로 out에 모은다(먼저 비운다). 속성을 읽지 못하는 선언은
// 건너뛴다. 오류: 할당 실패.
//
// 사용 예(선언을 하나씩 보인다):
//   Array<MaterialRerouteDeclaration> found(allocator);
//   if (auto read = CollectMaterialReroutes(view, allocator, found); !read) { return read; }
ROCKS_MATERIALSCHEMA_API Result<void>
CollectMaterialReroutes(const nodegraph::GraphReadView& view, Allocator& allocator,
                        Array<MaterialRerouteDeclaration>& out) noexcept;

// declarations(node 자신은 뺀다)와 겹치지 않는 이름을 out에 둔다(먼저 비운다 — UE MakeNameUnique).
// base가 비었으면 "Name"이다. 겹치면 "_1"·"_2"…를 붙이고 대소문자는 가리지 않는다. taken은 아직
// 문서에 없지만 함께 만드는 선언의 이름이다. 오류: 할당 실패.
ROCKS_MATERIALSCHEMA_API Result<void>
MakeMaterialRerouteName(Span<const MaterialRerouteDeclaration> declarations, Guid node,
                        StringView base, Span<const String> taken, Allocator& allocator,
                        StringBuilder<>& out) noexcept;

// id로 정하는 새 선언의 색이다(UE CookDeterminism::MakeRandomColor — 채도와 명도가 가장 높고 색상만
// 다르다).
ROCKS_MATERIALSCHEMA_API LinearColor MaterialRerouteColor(Guid id) noexcept;

} // namespace rocks::material
