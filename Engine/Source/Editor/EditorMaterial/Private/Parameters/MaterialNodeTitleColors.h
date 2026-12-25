#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/HashMap.h>
#include <Core/Math/Color.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>

namespace rocks::material {

class MaterialNodeCatalog;

} // namespace rocks::material

namespace rocks::nodegraph {

class GraphReadView;

} // namespace rocks::nodegraph

namespace rocks::editor {

// 종류가 아니라 그래프의 내용으로 정하는 노드 제목색이다(Docs/Design/MaterialEditor 13.5절 MED74 —
// UE HasDuplicateParameters·UMaterialGraphNode::GetNodeTitleColor). 이름과 종류가 같은 파라미터
// 노드가 둘 이상이면 밝은 청록이다. 이름 있는 재경유의 선언과 사용은 선언의 색이고, 선언을 잃은
// 사용은 검정이다(MED79).
// 나머지는 종류의 색(MaterialEditorVisuals)이다.
//
// 사용 예:
//   if (auto updated = colors.Update(view, catalog); updated && updated.Value()) { /* 다시 그린다
//   */ } const Optional<LinearColor> color = colors.Find(node.id);
class MaterialNodeTitleColors {
public:
    explicit MaterialNodeTitleColors(Allocator& allocator) noexcept
        : allocator_(allocator), colors_(allocator) {
    }

    // 색을 다시 정하고 앞과 다르면 참이다. 오류: 할당 실패(앞의 색이 남는다).
    Result<bool> Update(const nodegraph::GraphReadView& view,
                        const material::MaterialNodeCatalog& catalog) noexcept;

    // node의 색이다(종류의 색을 쓰면 빈 값).
    Optional<LinearColor> Find(const Guid& node) const noexcept;

private:
    Allocator& allocator_;
    HashMap<Guid, LinearColor> colors_;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
