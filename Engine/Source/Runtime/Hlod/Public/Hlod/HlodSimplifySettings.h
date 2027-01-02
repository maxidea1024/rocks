#pragma once

#include <Base/Types.h>
#include <Hlod/HlodLodSelection.h>
#include <Meta/Annotations.h>

namespace rocks {

// 줄이기 빌더의 설정이다(UE UHLODBuilderMeshSimplifySettings — Docs/Design/Hlod 4.4.1절).
//
// 스레드: 값 타입이다.
ROCKS_STRUCT()
struct HlodSimplifySettings {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Simplify", DisplayName = "LOD Selection",
                   Help = "Which LOD of the source meshes is read.")
    HlodLodSelection lodSelection = HlodLodSelection::ByDistance;
    ROCKS_PROPERTY(Edit, Category = "Simplify", DisplayName = "Specific LOD", Min = 0,
                   ShowIf = "lodSelection == HlodLodSelection::Specific")
    int32 specificLod = 0;
    // 층이 보이기 시작하는 거리에서 받아들이는 오차다(4.5절).
    ROCKS_PROPERTY(Edit, Category = "Simplify", DisplayName = "Pixel Error", Min = 0.01,
                   Help = "Error in pixels that is accepted at the distance where the layer "
                          "appears.")
    float pixelError = 1.0f;
    // 0이면 한도가 없다. 넘으면 오차가 커지더라도 이 수까지 줄인다.
    ROCKS_PROPERTY(Edit, Category = "Simplify", DisplayName = "Max Triangles", Min = 0,
                   Help = "Upper limit of triangles, even when the error grows. 0 means no limit.")
    int32 maxTriangles = 0;
    // 밖에서 보이지 않는 면을 뺀다(4.4.3절).
    ROCKS_PROPERTY(Edit, Category = "Simplify", DisplayName = "Remove Hidden Faces",
                   Help = "Removes faces that cannot be seen from outside.")
    bool removeHidden = true;
    // 아래쪽에서만 보이는 면도 보이지 않는 것으로 친다.
    ROCKS_PROPERTY(Edit, Advanced, Category = "Simplify", ShowIf = "removeHidden",
                   Help = "Also removes faces that can only be seen from below.")
    bool occludeFromBelow = true;
    // 목표 오차의 1/4까지만 쓴다.
    ROCKS_PROPERTY(Edit, Advanced, Category = "Simplify", Units = "Centimeters", Min = 0,
                   Help = "Vertices closer than this are joined before the mesh is reduced.")
    float weldDistance = 0.0f;
    // maxTriangles와 함께 쓸 수 없다. 한도를 맞추는 축소는 열린 변을 지키지 못한다.
    ROCKS_PROPERTY(Edit, Advanced, Category = "Simplify", EnableIf = "maxTriangles == 0",
                   Help = "Keeps open edges in place so that modular walls of neighboring cells "
                          "still meet. Cannot be used with a triangle limit.")
    bool lockBorders = false;

    friend bool operator==(const HlodSimplifySettings&,
                           const HlodSimplifySettings&) noexcept = default;
};

} // namespace rocks
