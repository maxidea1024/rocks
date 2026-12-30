#pragma once

#include <Core/Math/Color.h>
#include <MaterialSchema/SubsurfaceImplementation.h>
#include <Meta/Annotations.h>

// subsurface profile 하나의 값이다(Docs/Design/Renderer 32.6.2·32.6.5절, UE
// FSubsurfaceProfileStruct — EN/Classes/Engine/SubsurfaceProfile.h:28). SubsurfaceProfile 에셋과
// 렌더러 desc가 같은 구조체를 쓴다.
//
// UE와 다른 점: UE 구조체는 옛 Separable 칸(ScatterRadius·SubsurfaceColor·FalloffColor)과
// 업그레이드 표지(bEnableBurley·bEnableMeanFreePath)를 함께 저장하고 렌더러가 쓸 때마다
// 업그레이드한다. Rocks는 업그레이드 뒤 값만 저장한다(가져오기가 SubsurfaceProfileMath.h의
// 업그레이드 함수로 한 번 바꾼다). 그래서 기본값은 UE 생성자 기본값을 업그레이드한 값이다(UE 기본
// 에셋이 렌더러에 보이는 값과 같다).
//
// 색 칸의 alpha는 쓰지 않는다(UE HideAlphaChannel). 범위는 UE ClampMin·ClampMax·UIMax와 같다.
namespace rocks::material {

ROCKS_STRUCT()
struct SubsurfaceProfileSettings {
    ROCKS_GENERATED_BODY()

    // 여러 번 산란한 뒤 표면 색(UE SurfaceAlbedo). 기본값은 UE FalloffColor (1, 0.37, 0.3)을
    // MapFallOffColor2SurfaceAlbedoAndDiffuseMeanFreePath로 바꾼 값이다.
    ROCKS_PROPERTY(Edit, Category = "Burley Normalized", NoAlpha, Min = 0.01, Max = 1)
    LinearColor surfaceAlbedo{0.90604f, 0.33526f, 0.27184f, 1.0f};
    // 채널별 평균 자유 경로 비율(UE MeanFreePathColor — meanFreePathDistance에 곱한다).
    ROCKS_PROPERTY(Edit, Category = "Burley Normalized", NoAlpha, Min = 0.001, Max = 1)
    LinearColor meanFreePathColor{0.21203695f, 0.18212554f, 0.17358401f, 1.0f};
    // 평균 자유 경로 거리(cm, UE MeanFreePathDistance).
    ROCKS_PROPERTY(Edit, Category = "Burley Normalized", Min = 0.1, Max = 50)
    float meanFreePathDistance = 0.1f;
    // 장면 단위에 대한 profile 크기 배율(UE WorldUnitScale — UE 기본 0.1을 KERNEL_SIZE / 10으로
    // 나눈 값).
    ROCKS_PROPERTY(Edit, Category = "Burley Normalized", Min = 0.1, Max = 50)
    float worldUnitScale = 0.3333333f;
    // 산란 빛에 곱하는 색(UE Tint — 기본값은 UE SubsurfaceColor를 옮긴 값).
    ROCKS_PROPERTY(Edit, Category = "Burley Normalized", NoAlpha)
    LinearColor tint{0.48f, 0.41f, 0.28f, 1.0f};
    // 다른 profile과 맞닿은 경계에서 섞이는 색(UE BoundaryColorBleed).
    ROCKS_PROPERTY(Edit, Category = "Burley Normalized", NoAlpha)
    LinearColor boundaryColorBleed{1.0f, 1.0f, 1.0f, 1.0f};
    // 산란을 푸는 방식(UE Implementation).
    ROCKS_PROPERTY(Edit, Category = "Burley Normalized")
    SubsurfaceImplementation implementation = SubsurfaceImplementation::Burley;
    // 투과 소멸 배율(UE ExtinctionScale).
    ROCKS_PROPERTY(Edit, Category = "Transmission", Advanced, Min = 0.01, Max = 100,
                   SliderExponent = 24)
    float extinctionScale = 1.0f;
    // 투과에서 법선을 미는 양(UE NormalScale).
    ROCKS_PROPERTY(Edit, Category = "Transmission", Advanced, Min = 0.01, Max = 1, SliderMax = 0.99)
    float normalScale = 0.08f;
    // 투과 거리 배율(UE DistanceScale).
    ROCKS_PROPERTY(Edit, Category = "Transmission", Advanced, Min = 0.1, Max = 10)
    float distanceScale = 1.0f;
    // 투과 위상 함수의 앞쪽 산란 정도(UE ScatteringDistribution).
    ROCKS_PROPERTY(Edit, Category = "Transmission", Min = 0.01, Max = 1, SliderMax = 0.99)
    float scatteringDistribution = 0.93f;
    // 굴절률(UE IOR).
    ROCKS_PROPERTY(Edit, Category = "Transmission", DisplayName = "IOR", Min = 1, Max = 3)
    float ior = 1.55f;
    // 이중 반사의 첫 lobe 거칠기 배율(UE Roughness0).
    ROCKS_PROPERTY(Edit, Category = "Dual Specular", Min = 0.5, Max = 2)
    float roughness0 = 0.75f;
    // 이중 반사의 둘째 lobe 거칠기 배율(UE Roughness1).
    ROCKS_PROPERTY(Edit, Category = "Dual Specular", Min = 0.5, Max = 2)
    float roughness1 = 1.30f;
    // 둘째 lobe 비율(UE LobeMix).
    ROCKS_PROPERTY(Edit, Category = "Dual Specular", Min = 0.1, Max = 0.9)
    float lobeMix = 0.85f;
    // 투과 빛에 곱하는 색(UE TransmissionTintColor).
    ROCKS_PROPERTY(Edit, Category = "Transmission", NoAlpha, Min = 0.001, Max = 1)
    LinearColor transmissionTintColor{1.0f, 1.0f, 1.0f, 1.0f};
};

} // namespace rocks::material
