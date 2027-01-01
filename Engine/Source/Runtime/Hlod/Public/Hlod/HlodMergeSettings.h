#pragma once

#include <Base/Types.h>
#include <Hlod/HlodLodSelection.h>
#include <Hlod/HlodPolyteMode.h>
#include <Meta/Annotations.h>

namespace rocks {

// 합치기 빌더의 설정이다(UE UHLODBuilderMeshMergeSettings — Docs/Design/Hlod 4.3절). 층의 종류가
// 달라도 hlodBatching이 MeshSections인 Component는 이 설정으로 만든다.
//
// 스레드: 값 타입이다.
ROCKS_STRUCT()
struct HlodMergeSettings {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Merge", DisplayName = "LOD Selection",
                   Help = "Which LOD of the source meshes is read.")
    HlodLodSelection lodSelection = HlodLodSelection::ByDistance;
    ROCKS_PROPERTY(Edit, Category = "Merge", DisplayName = "Specific LOD", Min = 0,
                   ShowIf = "lodSelection == HlodLodSelection::Specific")
    int32 specificLod = 0;
    // 층이 보이기 시작하는 거리에서 받아들이는 오차다(4.5절).
    ROCKS_PROPERTY(Edit, Category = "Merge", DisplayName = "Pixel Error", Min = 0.01,
                   Help = "Error in pixels that is accepted at the distance where the layer "
                          "appears.")
    float pixelError = 1.0f;
    // 거짓이면 소스의 머티리얼을 그대로 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Merge",
                   Help = "Bakes the source materials into one. When off, the merged mesh keeps "
                          "the source materials.")
    bool bakeMaterials = false;
    // 부모와 값이 모두 같은 머티리얼 인스턴스를 한 구간으로 본다.
    ROCKS_PROPERTY(Edit, Category = "Merge", ShowIf = "!bakeMaterials",
                   Help = "Treats material instances with the same parent and values as one.")
    bool mergeEquivalentMaterials = true;
    ROCKS_PROPERTY(Edit, Category = "Merge",
                   Help = "Builds the merged mesh for Polyte. Auto turns it on when a source mesh "
                          "uses Polyte.")
    HlodPolyteMode polyte = HlodPolyteMode::Auto;

    friend bool operator==(const HlodMergeSettings&, const HlodMergeSettings&) noexcept = default;
};

} // namespace rocks
