#pragma once

#include <AssetRuntime/Package.h>
#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <PlantGraph/Parameters/PlantParameterOverride.h>
#include <PlantGraph/PlantBarkRecord.h>
#include <PlantGraph/PlantExportRecord.h>
#include <PlantGraph/PlantGraph.h>

namespace rocks {

// 식물 그래프 하나에서 밖으로 낸 값만 바꾼 변형이다(Docs/Design/Foliage 21.9절). 그래프를 고치면
// 변형도 따라 바뀐다. 내보내면 그래프의 것과 다른 에셋을 만든다.
//
// 편집기 전용이다. 게임은 내보낸 에셋만 읽는다.
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS(EditorOnly)
class ROCKS_PLANTGRAPH_API PlantGraphInstance final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit PlantGraphInstance([[maybe_unused]] Allocator& allocator) noexcept
#if ROCKS_WITH_EDITOR_DATA
        : graph(allocator), overrides(allocator), outputFolder(allocator), outputSuffix(allocator),
          exports(allocator), barkSheets(allocator)
#endif
    {
    }

#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Plant",
                   Help = "The plant graph whose values this instance changes.")
    SoftObjectRef<PlantGraph> graph;
    // 그래프의 기본값과 다르게 정한 값만 든다. 그래프에 없는 값은 쓰이지 않고 남는다.
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Parameters", FixedSize)
    Array<plant::PlantParameterOverride> overrides;
    // 비었으면 이 에셋이 든 폴더다.
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Export",
                   Help = "The folder of the exported assets. Empty uses the folder of this asset.")
    String outputFolder;
    // 만들 에셋의 이름 뒤에 붙는다. 비었으면 이 에셋의 이름이다.
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Export",
                   Help = "Added to the names of the exported assets. Empty uses the name of this "
                          "asset.")
    String outputSuffix;
    // 이 에셋이 만든 것의 기록이다. 그래프의 기록과 따로다.
    ROCKS_PROPERTY(EditorOnly) Array<plant::PlantExportRecord> exports;
    ROCKS_PROPERTY(EditorOnly) Array<plant::PlantBarkRecord> barkSheets;
#endif
};

} // namespace rocks
