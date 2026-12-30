#pragma once

#include <Base/Compiler.h>
#include <AssetRuntime/Package.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/ObjectRefs.h>

namespace rocks::asset_fixture {

// 편집 명령으로 고칠 수 있는 에셋이다(Docs/Design/RocksStrata/19-EditDocuments.ko.md 19.10절
// ST4e2a — 에셋 문서 편집·저장·undo 시험). level은 Edit 필드다(명령이 쓴다).
ROCKS_CLASS()
struct EditableAsset final : Asset {
    ROCKS_GENERATED_BODY()

    explicit EditableAsset(Allocator& allocator) noexcept {
        (void)allocator;
    }

    ROCKS_PROPERTY(Edit) int32 level = 0;
};

// 다른 에셋 객체를 하드 참조하는 편집 에셋이다(Docs/Design/RocksStrata 29장 ST6b3d 세부 6 —
// Inspector 에셋 객체 참조 시험). target은 EditableAsset 대표 객체, any는 아무 에셋(NoClear)이다.
ROCKS_CLASS()
struct EditableLinkAsset final : Asset {
    ROCKS_GENERATED_BODY()

    explicit EditableLinkAsset(Allocator& allocator) noexcept {
        (void)allocator;
    }

    ROCKS_PROPERTY(Edit, Category = "Links") ObjectRef<EditableAsset> target;
    ROCKS_PROPERTY(Edit, Category = "Links", NoClear) WeakObjectRef<Asset> any;
};

// 편집할 수 있는 노드 속성 struct 둘이다(Docs/Design/MaterialEditor 7장 ME2a — 노드 대리 객체
// 시험). 형이 다른 노드를 함께 고르는 시험이 둘을 쓴다. tag는 Name pool이 같은지 본다.
ROCKS_STRUCT()
struct EditableNodeProperties {
    ROCKS_GENERATED_BODY()

    explicit EditableNodeProperties(Allocator& allocator) noexcept : label(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Values") int32 level = 1;
    ROCKS_PROPERTY(Edit, Category = "Values") String label;
    ROCKS_PROPERTY(Edit, Category = "Values") Name tag;
};

ROCKS_STRUCT()
struct EditableNodeWeight {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Values") int32 weight = 0;
};

// 노드 그래프를 가진 편집 에셋이다(Docs/Design/NodeGraph 8.7절 NG4 — 그래프 편집 세션·명령
// 시험). graph·layout은 머티리얼처럼 Edit 노출 없는 EditorOnly 필드이고(그래프 명령만 바꾼다),
// level은 같은 Transaction에 섞는 값 편집용 Edit 필드다.
ROCKS_CLASS()
struct EditableGraphAsset final : Asset {
    ROCKS_GENERATED_BODY()

    explicit EditableGraphAsset(Allocator& allocator) noexcept
#if ROCKS_WITH_EDITOR_DATA
        : graph(allocator), layout(allocator)
#endif
    {
        (void)allocator;
    }

#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(EditorOnly) nodegraph::GraphDocument graph;
    ROCKS_PROPERTY(EditorOnly) nodegraph::GraphDocumentLayout layout;
#endif
    ROCKS_PROPERTY(Edit) int32 level = 0;
};

} // namespace rocks::asset_fixture
