#pragma once

#include <Hlod/HlodInstanceFilter.h>
#include <Hlod/HlodInstanceLod.h>
#include <Meta/Annotations.h>

namespace rocks {

// 인스턴스 빌더의 설정이다(UE UHLODBuilderInstancingSettings — Docs/Design/Hlod 4.2절). 층의 종류가
// 달라도 hlodBatching이 Instances인 Component는 이 설정으로 만든다.
//
// 스레드: 값 타입이다.
ROCKS_STRUCT()
struct HlodInstancesSettings {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Instances", DisplayName = "LOD",
                   Help = "Mesh LOD the instances draw with.")
    HlodInstanceLod lod = HlodInstanceLod::Lowest;
    // 거짓이면 Polyte 메시도 대체 메시의 마지막 LOD로 그린다(UE bDisallowNanite의 반대).
    ROCKS_PROPERTY(Edit, Category = "Instances",
                   Help = "Draw Polyte meshes with Polyte. When off, they draw with the last LOD "
                          "of their fallback mesh.")
    bool allowPolyte = true;
    ROCKS_PROPERTY(Edit, Category = "Instances", DisplayName = "Filter Small Instances",
                   Help = "Leaves out instances whose bounds are smaller than the value below.")
    HlodInstanceFilter filter = HlodInstanceFilter::None;
    // filter에 따라 cm, cm², cm³다.
    ROCKS_PROPERTY(Edit, Category = "Instances", Min = 0,
                   ShowIf = "filter != HlodInstanceFilter::None",
                   Help = "Smallest value that is kept, in centimeters, square centimeters or "
                          "cubic centimeters.")
    float filterValue = 0.0f;

    friend bool operator==(const HlodInstancesSettings&,
                           const HlodInstancesSettings&) noexcept = default;
};

} // namespace rocks
