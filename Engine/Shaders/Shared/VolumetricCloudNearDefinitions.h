// 가까운 구름의 매질을 표본 칸마다 여러 자리에서 읽는 규칙의 값이다(Docs/Design/Renderer 44.5g절
// VC8c 21). HLSL(Fog/VolumetricCloudCommon.rsh)과 CPU 참조(VolumetricCloud.cpp)가 함께 쓴다.
#pragma once

// 자리 사이의 간격은 카메라까지의 거리 × 이 값보다 촘촘하지 않다. 멀수록 같은 점이 작게 보인다.
#define VOLUMETRIC_CLOUD_NEAR_SPACING_PER_DISTANCE 0.008

// 칸 하나에서 읽는 자리의 상한이다. 칸이 아무리 길어도 비용이 이보다 늘지 않는다.
#define VOLUMETRIC_CLOUD_NEAR_MAX_PARTS 8
