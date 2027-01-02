#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>
#include <MeshModelingTools/Tools/BindSkinToolType.h>
#include <Object/Object.h>

namespace rocks::editor {

// Bind Skin 도구의 설정이다(Docs/Design/MeshModeling 5.2절 — UE USkinWeightsBindingToolProperties).
ROCKS_CLASS(Transient)
struct ROCKS_MESHMODELINGTOOLS_API BindSkinToolSettings final : Object {
    ROCKS_GENERATED_BODY()

    // 도구를 켤 때마다 꺼진다.
    ROCKS_PROPERTY(Edit, Category = "Tool", DisplayName = "Confirm Current Settings",
                   Help = "The weights of the whole mesh are replaced. Turn this on to be able to "
                          "accept the result.")
    bool confirmed = false;

    ROCKS_PROPERTY(Edit, Category = "Binding", DisplayName = "Binding Type",
                   Help = "How the distance between a vertex and a bone is measured.")
    BindSkinToolType type = BindSkinToolType::DirectDistance;
    ROCKS_PROPERTY(Edit, Category = "Binding", Min = 0, Max = 1,
                   Help = "Lower values let bones that are farther away have more influence.")
    float stiffness = 0.2f;
    ROCKS_PROPERTY(Edit, Category = "Binding", Min = 1, Max = 12, SliderMax = 10,
                   Help = "How many bones a vertex follows at most.")
    int32 maxInfluences = 5;
    ROCKS_PROPERTY(Edit, Category = "Binding", Min = 1, Max = 1024, SliderMin = 8,
                   EnableIf = "type == BindSkinToolType::GeodesicVoxel",
                   Help = "How many cells the longest side of the mesh is divided into.")
    int32 voxelResolution = 128;
};

} // namespace rocks::editor
