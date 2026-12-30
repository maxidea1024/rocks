#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::nodegraph {

class GraphCommandList;

} // namespace rocks::nodegraph

namespace rocks::editor {

class MaterialNodeAssets;
struct MaterialGraphEditContext;

// 노드를 다른 종류로 바꾸는 명령이다(Docs/Design/MaterialEditor 13.4절 MED66).
enum class MaterialNodeConversion : uint8 {
    Parameter,
    Constant,
    TextureObject,
    TextureSample,
    // 벡터 파라미터를 double로, 다시 float으로 바꾼다.
    Double,
    Float
};

// 바뀐 노드 하나다.
struct MaterialConvertedNode {
    Guid before{};
    Guid after{};
};

// 종류가 type인 노드를 conversion으로 바꿀 수 있는지다.
bool CanConvertMaterialNode(StringView type, MaterialNodeConversion conversion) noexcept;

// nodes 가운데 바꿀 수 있는 것을 새 노드로 바꾸는 명령을 commands에 더하고 converted에 담는다(먼저
// 비운다). 새 노드는 원래 자리에 서고 값·설명·연결을 이어받는다. 갈 핀이 없는 연결은 끊긴다. 새
// 파라미터의 이름은 서로도 겹치지 않는다. assets는 텍스처의 종류와 샘플러를 정한다.
//
// 사용 예:
//   Array<MaterialConvertedNode> converted(allocator);
//   if (auto built = BuildMaterialNodeConversion(context, selected,
//   MaterialNodeConversion::Parameter,
//                                                assets, converted, commands); !built) { ... }
//   model.Execute(commands, title);
//
// 오류: 그래프 없음 NotFound, 속성 Record 오류, 할당 실패. 실패하면 commands는 버린다.
Result<void> BuildMaterialNodeConversion(const MaterialGraphEditContext& context,
                                         Span<const Guid> nodes, MaterialNodeConversion conversion,
                                         MaterialNodeAssets& assets,
                                         Array<MaterialConvertedNode>& converted,
                                         nodegraph::GraphCommandList& commands) noexcept;

} // namespace rocks::editor
