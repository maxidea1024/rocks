#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>
#include <MeshModelingTools/Tools/SmoothToolType.h>
#include <Object/Object.h>

namespace rocks::editor {

// Smooth 도구의 설정이다(Docs/Design/MeshModeling 4.3절 — UE USmoothMeshToolProperties와 방식마다의
// 설정). 고른 방식의 값만 보이고 쓰인다.
ROCKS_CLASS(Transient)
struct ROCKS_MESHMODELINGTOOLS_API SmoothToolSettings final : Object {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Smoothing", DisplayName = "Smoothing Type",
                   Help = "How the mesh is smoothed.")
    SmoothToolType type = SmoothToolType::FastIterative;

    ROCKS_PROPERTY(Edit, Category = "Smoothing", DisplayName = "Smoothing Per Step", Min = 0,
                   Max = 1, ShowIf = "type == SmoothToolType::FastIterative",
                   Help = "How far a vertex moves toward its neighbors in one step.")
    float iterativeStrength = 0.8f;
    ROCKS_PROPERTY(Edit, Category = "Smoothing", DisplayName = "Steps", Min = 0, Max = 1000,
                   SliderMax = 100, ShowIf = "type == SmoothToolType::FastIterative",
                   Help = "How many times the smoothing is repeated.")
    int32 iterativeSteps = 10;
    ROCKS_PROPERTY(Edit, Category = "Smoothing", ShowIf = "type == SmoothToolType::FastIterative",
                   Help = "Also smooths the open edges of the mesh, along the edge.")
    bool smoothBoundary = true;

    ROCKS_PROPERTY(Edit, Category = "Smoothing", Min = 0, Max = 100, SliderMax = 1,
                   ShowIf = "type == SmoothToolType::FastImplicit",
                   Help = "How strongly the mesh is smoothed.")
    float smoothness = 0.2f;
    ROCKS_PROPERTY(Edit, Category = "Smoothing", DisplayName = "Preserve UVs",
                   ShowIf = "type == SmoothToolType::FastImplicit",
                   Help = "Keeps the shape of the triangles, so the UVs stretch less.")
    bool implicitPreserveUvs = true;
    ROCKS_PROPERTY(Edit, Category = "Smoothing", Min = 0, Max = 10, SliderMax = 1,
                   ShowIf = "type == SmoothToolType::FastImplicit",
                   Help = "Pushes the surface out to make up for the lost volume.")
    float volumeCorrection = 0.0f;

    ROCKS_PROPERTY(Edit, Category = "Smoothing", DisplayName = "Smoothing Per Step", Min = 0,
                   Max = 1, ShowIf = "type == SmoothToolType::IterativeDiffusion",
                   Help = "How strongly one step smooths.")
    float diffusionStrength = 0.8f;
    ROCKS_PROPERTY(Edit, Category = "Smoothing", DisplayName = "Steps", Min = 0, Max = 1000,
                   SliderMax = 10, ShowIf = "type == SmoothToolType::IterativeDiffusion",
                   Help = "How many times the diffusion is repeated.")
    int32 diffusionSteps = 1;
    ROCKS_PROPERTY(Edit, Category = "Smoothing", DisplayName = "Preserve UVs",
                   ShowIf = "type == SmoothToolType::IterativeDiffusion",
                   Help = "Keeps the shape of the triangles, so the UVs stretch less.")
    bool diffusionPreserveUvs = true;
};

} // namespace rocks::editor
