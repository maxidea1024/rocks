#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Object/AssetId.h>

namespace rocks {

class AssetIndex;
class EditorPackageSet;

} // namespace rocks

namespace rocks::material {

class MaterialNodeCatalog;

} // namespace rocks::material

namespace rocks::nodegraph {

class GraphReadView;
struct GraphNode;
struct GraphNodeTitle;

} // namespace rocks::nodegraph

namespace rocks::editor {

// asset의 이름(경로의 끝)을 out에 쓴다. 이름을 바꾼 에셋은 색인이 먼저 알고, 저장하지 않은 새
// 에셋은 연 패키지가 안다. 가를 수 없는 경로면 경로 그대로다. 둘 다 모르면 거짓이고 out은 그대로다.
// 오류: 할당 실패.
Result<bool> ReadMaterialAssetName(Allocator& allocator, const AssetIndex& index,
                                   const EditorPackageSet& packages, AssetId asset,
                                   String& out) noexcept;

// 머티리얼 노드의 제목에 문서만으로는 알 수 없는 에셋 이름을 더한다(Docs/Design/MaterialEditor
// 13.6절 MED78): 함수 호출은 함수의 노출 이름이나 에셋 이름, 컬렉션 노드는 컬렉션 이름, 결과 노드는
// 머티리얼의 이름이다. 노출 이름은 저장한 값이다(색인의 태그).
//
// 수명: index·packages·catalog는 이 객체보다 오래 산다. 소유 스레드 전용이다.
//
// 사용 예:
//   nodegraph::GraphNodeTitle title(allocator);
//   if (auto read = titles.Read(view, node, title); !read) {
//       return read;
//   }
class MaterialAssetTitles final {
public:
    struct Sources {
        const AssetIndex& index;
        const EditorPackageSet& packages;
        const material::MaterialNodeCatalog& catalog;
        // 그래프를 가진 에셋이다.
        AssetId material{};
    };

    MaterialAssetTitles(Allocator& allocator, const Sources& sources) noexcept
        : allocator_(allocator), sources_(sources) {
    }

    MaterialAssetTitles(const MaterialAssetTitles&) = delete;
    MaterialAssetTitles& operator=(const MaterialAssetTitles&) = delete;

    // node의 제목을 에셋 이름까지 넣어 out에 쓴다(먼저 비운다). 오류: 할당 실패, pool에 없는 종류
    // 이름.
    Result<void> Read(const nodegraph::GraphReadView& view, const nodegraph::GraphNode& node,
                      nodegraph::GraphNodeTitle& out) const noexcept;

    // 문서에서 읽은 제목(nodegraph::ReadGraphNodeTitle)에 에셋 이름을 넣는다. 에셋을 모르거나
    // 속성을 읽지 못하면 그대로 둔다. 오류: 할당 실패.
    Result<void> Adjust(const nodegraph::GraphNode& node,
                        nodegraph::GraphNodeTitle& title) const noexcept;

    // 이름이 바뀌었을 수 있으면 달라지는 번호다(에셋 색인의 revision).
    uint64 Revision() const noexcept;

private:
    // 함수의 노출 이름이다. 없으면 에셋 이름이고, 함수를 모르면 거짓이다.
    Result<bool> ReadFunctionName(AssetId function, String& out) const noexcept;

    Allocator& allocator_;
    Sources sources_;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
