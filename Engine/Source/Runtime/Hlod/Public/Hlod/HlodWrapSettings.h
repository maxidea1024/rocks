#pragma once

#include <Base/Types.h>
#include <Hlod/HlodBaseCapping.h>
#include <Hlod/HlodLodSelection.h>
#include <Meta/Annotations.h>

namespace rocks {

// 감싸기 빌더의 설정이다(UE UHLODBuilderMeshApproximateSettings — Docs/Design/Hlod 4.4.2절).
//
// 스레드: 값 타입이다.
ROCKS_STRUCT()
struct HlodWrapSettings {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Wrap", DisplayName = "LOD Selection",
                   Help = "Which LOD of the source meshes is read.")
    HlodLodSelection lodSelection = HlodLodSelection::ByDistance;
    ROCKS_PROPERTY(Edit, Category = "Wrap", DisplayName = "Specific LOD", Min = 0,
                   ShowIf = "lodSelection == HlodLodSelection::Specific")
    int32 specificLod = 0;
    // 층이 보이기 시작하는 거리에서 받아들이는 오차다(4.5절).
    ROCKS_PROPERTY(Edit, Category = "Wrap", DisplayName = "Pixel Error", Min = 0.01,
                   Help = "Error in pixels that is accepted at the distance where the layer "
                          "appears.")
    float pixelError = 1.0f;
    // voxel 한 변(cm)이다. 0이면 pixelError의 오차와 같다.
    ROCKS_PROPERTY(Edit, Category = "Wrap", Units = "Centimeters", Min = 0,
                   Help = "Size of the voxels the shell is built from. 0 uses the pixel error.")
    float accuracy = 0.0f;
    // 축마다의 상한이다. 넘으면 voxel을 키운다.
    ROCKS_PROPERTY(Edit, Advanced, Category = "Wrap", DisplayName = "Max Voxels Per Axis", Min = 16,
                   Max = 2048,
                   Help = "Larger voxels are used when a cell would need more than this.")
    int32 maxVoxels = 1024;
    // 얇은 판을 부풀려 구멍이 나지 않게 한다.
    ROCKS_PROPERTY(Edit, Advanced, Category = "Wrap",
                   Help = "Thickens thin parts so that they survive.")
    bool autoThicken = true;
    // 부풀린 두께가 voxel의 몇 배인지다.
    ROCKS_PROPERTY(Edit, Advanced, Category = "Wrap", ShowIf = "autoThicken", Min = 0.1, Max = 10,
                   Help = "Thickness of thin parts as a multiple of the voxel size.")
    float thickenRatio = 1.5f;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Wrap",
                   Help = "Leaves out parts that are tiny compared to the whole cell.")
    bool ignoreTinyParts = true;
    // 소스 상자의 가장 긴 변에 대한 비다.
    ROCKS_PROPERTY(Edit, Advanced, Category = "Wrap", ShowIf = "ignoreTinyParts", Min = 0, Max = 1,
                   Help = "Parts smaller than this share of the longest side are left out.")
    float tinyPartRatio = 0.05f;
    // 안팎을 가르는 winding number다.
    ROCKS_PROPERTY(Edit, Advanced, Category = "Wrap", Min = 0.01, Max = 0.99,
                   Help = "Lower values close larger openings.")
    float windingThreshold = 0.5f;
    ROCKS_PROPERTY(Edit, Category = "Wrap", Help = "Closes small gaps between parts.")
    bool fillGaps = true;
    ROCKS_PROPERTY(Edit, Category = "Wrap", Units = "Centimeters", Min = 0.01, ShowIf = "fillGaps",
                   Help = "Gaps narrower than about twice this are closed.")
    float gapDistance = 10.0f;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Wrap",
                   Help = "How the open bottom of meshes that stand on the ground is closed.")
    HlodBaseCapping baseCapping = HlodBaseCapping::None;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Wrap",
                   Help = "Also removes faces that can only be seen from below.")
    bool occludeFromBelow = true;
    // 0이면 한도가 없다.
    ROCKS_PROPERTY(Edit, Category = "Wrap", DisplayName = "Max Triangles", Min = 0,
                   Help = "Upper limit of triangles, even when the error grows. 0 means no limit.")
    int32 maxTriangles = 0;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Wrap", Units = "Degrees", Min = 0, Max = 180,
                   Help = "Edges sharper than this get split normals.")
    float hardNormalAngle = 60.0f;

    friend bool operator==(const HlodWrapSettings&, const HlodWrapSettings&) noexcept = default;
};

} // namespace rocks
