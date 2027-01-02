#pragma once

#include <Base/Guid.h>
#include <Core/Math/Color.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/MaterialTraitsDesc.h>
#include <NodeGraph/GraphDocument.h>

// 머티리얼의 속성 하나를 정하는 자리를 찾는다(Docs/Design/TextureGraph.ko.md 5.8절). 텍스처로 구울
// 때 그 자리의 값만 번역한다.
namespace rocks {

struct MaterialAttributeSource {
    // 결과 노드다.
    Guid output{};
    // 값을 이은 핀이다: 속성의 핀, "Attributes"(속성 집합), "Surface"(표면). 비었으면 이은 것이
    // 없고 값은 constant다.
    StringView pin{};
    LinearColor constant{0.0f, 0.0f, 0.0f, 1.0f};
};

// attribute("BaseColor"처럼 결과 노드의 핀 이름)를 정하는 자리다. 번역과 같은 순서로 본다:
// 이은 Surface 핀, useMaterialAttributes면 Attributes 핀, 아니면 그 속성의 핀이다. 이은 것이
// 없으면 핀에 적은 값이나 기본값이다.
//
// 사용 예:
//   auto source = FindMaterialAttributeSource(allocator, prepared.Root()->graph, prepared.Traits(),
//                                             catalog.Catalog(), names, "Roughness");
//   if (source && source.Value().pin.IsEmpty()) { ... 색 하나다 ... }
//
// 오류: 결과 노드가 없거나 모르는 속성이면 InvalidArgument, 할당 실패. 에디터 데이터 없는
// 빌드에서는 부르지 않는다.
ROCKS_MATERIALCOOK_API Result<MaterialAttributeSource>
FindMaterialAttributeSource(Allocator& allocator, const nodegraph::GraphDocument& document,
                            const material::MaterialTraitsDesc& traits,
                            const material::MaterialNodeCatalog& catalog, const NamePool& names,
                            StringView attribute) noexcept;

} // namespace rocks
