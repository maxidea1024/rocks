#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <MaterialSchema/Nodes/Custom/CustomDefine.h>
#include <MaterialSchema/Nodes/Custom/CustomInput.h>
#include <MaterialSchema/Nodes/Custom/CustomNodeEnums.h>
#include <MaterialSchema/Nodes/Custom/CustomOutput.h>
#include <Meta/Annotations.h>

// Custom Hlsl 노드의 속성이다(Docs/Design/MaterialSystem 19.6·19.13절, UE UMaterialExpressionCustom
// — RE/Public/Materials/MaterialExpressionCustom.h). 이름·기본값은 UE와 같다(b 접두를 떼고
// camelCase).
namespace rocks::material {

ROCKS_STRUCT()
struct CustomHlslProperties {
    ROCKS_GENERATED_BODY()

    explicit CustomHlslProperties(Allocator& allocator) noexcept
        : code(allocator), description(allocator), inputs(allocator), additionalOutputs(allocator),
          additionalDefines(allocator), includeFilePaths(allocator) {
    }

    // HLSL 본문이다. 노드 메뉴로 만든 새 노드에는 이름 없는 입력이 하나 있다(MaterialGraphSchema
    // WriteNewNodeProperties — UE 생성자와 같다).
    ROCKS_PROPERTY(Edit, Category = "Custom", MultiLine) String code;
    ROCKS_PROPERTY(Edit, Category = "Custom")
    CustomOutputType outputType = CustomOutputType::Float3;
    ROCKS_PROPERTY(Edit, Category = "Custom") String description;
    ROCKS_PROPERTY(Edit, Category = "Custom") Array<CustomInput> inputs;
    ROCKS_PROPERTY(Edit, Category = "Custom") Array<CustomOutput> additionalOutputs;
    ROCKS_PROPERTY(Edit, Category = "Custom") Array<CustomDefine> additionalDefines;
    ROCKS_PROPERTY(Edit, Category = "Custom") Array<String> includeFilePaths;
    ROCKS_PROPERTY(Edit, Category = "Custom")
    CustomClipInstruction containsClipInstruction = CustomClipInstruction::Search;
    ROCKS_PROPERTY(DisplayOnly, Category = "Custom") bool showCode = false;
};

} // namespace rocks::material
