#pragma once

#include <AssetRuntime/Package.h>
#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <NodeGraph/GraphDocument.h>
#include <PlantGraph/Parameters/PlantGraphParameter.h>
#include <PlantGraph/PlantBarkRecord.h>
#include <PlantGraph/PlantExportRecord.h>

namespace rocks {

// 식물 하나를 만드는 법을 담은 에셋이다(Docs/Design/Foliage 15.3절 — UE UProceduralVegetation).
// 노드 그래프가 씨앗에서 뼈대를 기르고 고치며, 편집기가 그 결과를 메시와 식생 에셋으로 내보낸다.
//
// 편집기 전용이다. 게임은 내보낸 에셋만 읽는다. 쿠킹에서 빠지고, 게임 콘텐츠가 직접 참조하면 쿠킹
// 오류다.
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS(EditorOnly)
class ROCKS_PLANTGRAPH_API PlantGraph final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit PlantGraph([[maybe_unused]] Allocator& allocator) noexcept
#if ROCKS_WITH_EDITOR_DATA
        : document(allocator), layout(allocator), parameters(allocator), exports(allocator),
          barkSheets(allocator)
#endif
    {
    }

#if ROCKS_WITH_EDITOR_DATA
    // 노드 그래프 문서(도메인 `Plant`)와 그 배치다.
    ROCKS_PROPERTY(EditorOnly) nodegraph::GraphDocument document;
    ROCKS_PROPERTY(EditorOnly) nodegraph::GraphDocumentLayout layout;
    // 밖으로 낸 값이다. 보이는 차례다(Docs/Design/Foliage 21.9절).
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Parameters", FixedSize)
    Array<plant::PlantGraphParameter> parameters;
    // Export 노드마다 마지막으로 만든 것이다(Docs/Design/Foliage 19.5절).
    ROCKS_PROPERTY(EditorOnly) Array<plant::PlantExportRecord> exports;
    // Bark Sheet 노드마다 마지막으로 구운 것이다(Docs/Design/Foliage 20.7절).
    ROCKS_PROPERTY(EditorOnly) Array<plant::PlantBarkRecord> barkSheets;
#endif
};

} // namespace rocks
