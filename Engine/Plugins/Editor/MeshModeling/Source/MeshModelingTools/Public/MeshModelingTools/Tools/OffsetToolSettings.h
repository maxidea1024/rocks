#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>
#include <MeshModelingTools/Tools/OffsetToolType.h>
#include <Object/Object.h>

namespace rocks::editor {

// Offset 도구의 설정이다(Docs/Design/MeshModeling 4.3절 — UE UOffsetMeshToolProperties와 방식마다의
// 설정). 고른 방식의 값만 보이고 쓰인다.
ROCKS_CLASS(Transient)
struct ROCKS_MESHMODELINGTOOLS_API OffsetToolSettings final : Object {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Offset", DisplayName = "Offset Type",
                   Help = "How the mesh is offset.")
    OffsetToolType type = OffsetToolType::Iterative;
    ROCKS_PROPERTY(Edit, Category = "Offset", Min = -10000, Max = 100000, SliderMin = -10,
                   SliderMax = 10, Help = "How far the surface moves along its normals, in cm.")
    float distance = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Offset", ShowIf = "type == OffsetToolType::Iterative",
                   Help = "Keeps the original surface too and closes the gap between the two.")
    bool createShell = false;

    ROCKS_PROPERTY(Edit, Category = "Offset", Min = 0, Max = 1000, SliderMax = 100,
                   ShowIf = "type == OffsetToolType::Iterative",
                   Help = "The distance is split into this many steps.")
    int32 steps = 10;
    ROCKS_PROPERTY(Edit, Category = "Offset", ShowIf = "type == OffsetToolType::Iterative",
                   Help = "Also moves the open edges of the mesh.")
    bool offsetBoundaries = true;
    ROCKS_PROPERTY(Edit, Category = "Offset", Min = 0, Max = 1,
                   ShowIf = "type == OffsetToolType::Iterative",
                   Help = "How much each step is smoothed.")
    float smoothingPerStep = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Offset", ShowIf = "type == OffsetToolType::Iterative",
                   Help = "Moves the smoothed vertices back onto the offset surface.")
    bool reprojectSmooth = false;

    ROCKS_PROPERTY(Edit, Category = "Offset", Min = 0, Max = 100, SliderMax = 1,
                   ShowIf = "type == OffsetToolType::Implicit",
                   Help = "Higher values keep closer to the offset distance, lower values keep "
                          "the original details.")
    float smoothness = 0.2f;
    ROCKS_PROPERTY(Edit, Category = "Offset", DisplayName = "Preserve UVs",
                   ShowIf = "type == OffsetToolType::Implicit",
                   Help = "Keeps the shape of the triangles, so the UVs stretch less.")
    bool preserveUvs = true;
};

} // namespace rocks::editor
