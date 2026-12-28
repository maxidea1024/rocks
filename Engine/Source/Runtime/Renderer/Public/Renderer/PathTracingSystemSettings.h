#pragma once

#include <Base/Types.h>

namespace rocks::render {

// 모든 view의 경로 추적에 걸리는 설정이다(Docs/Design/RayScene 10.9절 — CVar render.path_tracing.*,
// UE r.PathTracing.*). enabled와 denoiser를 뺀 값이 바뀌면 누적을 다시 시작한다.
struct PathTracingSystemSettings {
    // 거짓이면 경로 추적 view를 그리지 않는다.
    bool enabled = true;
    // 0보다 크면 모든 view의 목표 표본 수다. 아니면 view의 후처리 설정을 쓴다.
    int32 samplesPerPixel = -1;
    // 0 이상이면 모든 view의 튕김 수다. 음수면 view의 후처리 설정을 쓴다.
    int32 maxBounces = -1;
    // 픽셀 필터(Gaussian)의 폭(픽셀)이다. 0이면 픽셀의 가운데만 쏜다.
    float filterWidth = 3.0f;
    // 튕긴 광선 하나가 가져오는 빛의 상한(노출을 곱한 값)이다. 0이면 자르지 않고, 음수면 view의
    // 후처리 설정을 쓴다.
    float maxPathIntensity = -1.0f;
    // 0이면 모든 view에서 끄고, 0보다 크면 켠다. 음수면 view의 후처리 설정을 쓴다. 차례로 튕긴
    // 광선이 만난 자체발광, 렌즈에서 쏘는 피사계 심도다(11.2·11.3절).
    int32 emissiveMaterials = -1;
    int32 referenceDepthOfField = -1;
    // 거친 면에서 튕긴 뒤에 만나는 표면을 그만큼 거칠게 본다. 흰 점이 줄고 caustics가 흐려진다.
    bool approximateCaustics = true;
    // 경로 하나가 튕기지 않고 지나갈 수 있는 반투명 면의 여유다(10.13.2절). 하나마다 pass가 늘고,
    // 다 쓴 경로의 뒤는 검다.
    int32 maxTransparentLayers = 8;
    // 표면 아래로 들어간 빛이 흩어지는 횟수의 상한이다(12.5절). 다 써도 나오지 못한 빛은 없어진다.
    // 0이면 표면 아래의 산란을 그 표면의 확산으로 본다.
    int32 maxSubsurfaceBounces = 256;
    // 표면 아래에서 들어온 면 쪽으로 이끄는 걸음의 비율이다(0–1). 답은 같고 잡음과 걸음 수가
    // 바뀐다.
    float subsurfaceGuidingRatio = 0.5f;
    // 거친 반사와 유리가 한 번의 산란으로 잃는 빛을 돌려준다(12.6절). 거짓이면 Raster와 같은
    // 식이다.
    bool energyConservation = true;
    // 경로의 거칠기가 이것 이상이면 데칼을 보지 않는다(10.15.1절). 0이면 데칼이 없고 1이면 언제나
    // 보인다.
    float decalRoughnessCutoff = 0.15f;
    // 하늘의 밝은 쪽으로 그림자 광선을 쏜다(11.1절). 거짓이면 빗나간 광선만 하늘을 보므로 잡음이
    // 늘고 답은 같다.
    bool skyLightSampling = true;
    // 대기를 경로 안에서 적분한다(13.1절). 0이면 모든 view에서 끄고, 0보다 크면 켠다. 음수면 view의
    // 후처리 설정을 쓴다.
    int32 referenceAtmosphere = -1;
    // 대기를 적분하는 view에서 카메라에도 행성의 땅이 보인다. 거짓이면 대기에서 산란한 빛만 땅을
    // 본다.
    bool atmosphereGround = false;
    // 볼륨을 지난 비율을 식으로 구한다. 거짓이면 걸으며 어림한다. 답은 같고 잡음과 비용이 다르다.
    bool analyticTransmittance = true;
    // 광선 하나가 볼륨에서 걷는 걸음의 상한이다(1 이상). 모자라면 뒤쪽의 볼륨이 산란하지 않는다.
    // 이질 볼륨의 격자를 지나는 광선은 격자의 칸 수만큼 더 걷는다.
    int32 maxVolumeSteps = 768;
    // 안개의 높이 아래에서 밀도가 커지는 배수의 상한이다(1 이상).
    float fogDensityClamp = 8.0f;
    // 볼륨을 지나는 광선 위에서 국소 광원을 따로 고른다(13.10절). 거짓이면 빛이 산란한 자리에서만
    // 광원을 보므로 광원 가까이의 잡음이 는다. 답은 같다.
    bool volumeLightSampling = true;
    // 이질 볼륨을 담는 격자의 가장 작은 칸(cm, 0보다 큼)이다(13.8절). 볼륨의 minimumVoxelSize가 더
    // 크면 그것을 쓴다.
    float heterogeneousVoxelSize = 4.0f;
    // 대기를 적분하는 view에서 볼륨 구름도 경로 안에서 적분한다(13.9절). 거짓이면 Raster의 구름을
    // 합친다.
    bool referenceClouds = true;
    // 빈 하늘을 건너뛰는 구름 맵의 한 변의 칸 수와, 칸마다 머티리얼을 재는 횟수다(1 이상).
    int32 cloudMapResolution = 512;
    int32 cloudMapSamples = 64;
    // 구름 안의 다중 산란이다. 0이면 한 번만 산란하고, 1이면 머티리얼의 옥타브로 어림하고, 2면
    // 끝까지 튕긴다.
    int32 cloudMultipleScattering = 1;
    // 지나온 거칠기가 이보다 큰 경로는 구름을 보지 않는다(0–1). cloudMultipleScattering이 2면
    // 언제나 본다.
    float cloudRoughnessCutoff = 0.05f;
    // 이미 충분히 고른 픽셀은 더 쏘지 않는다(11.4절). 톤매핑 뒤의 오차가
    // adaptiveErrorThreshold(0보다 큼)보다 작으면 쉰다.
    bool adaptiveSampling = false;
    float adaptiveErrorThreshold = 0.001f;
    // 다 쌓은 그림의 잡음을 없앤다(11.5절). 0이면 모든 view에서 끄고, 0보다 크면 켠다. 음수면
    // view의 후처리 설정을 쓴다. 잡음 제거기는 플러그인이 낸다.
    int32 denoiser = -1;

    bool operator==(const PathTracingSystemSettings&) const noexcept = default;
};

} // namespace rocks::render
