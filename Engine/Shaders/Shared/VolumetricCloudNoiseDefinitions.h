// 볼륨 구름 추적의 첫 표본을 흔드는 잡음이 프레임마다 옮기는 폭이다(Docs/Design/Renderer 44.5g절
// VC8c 18). HLSL(Fog/VolumetricCloudTrace.rsf)과 시험(VolumetricCloudTests.cpp, 장면 CL의 CPU
// 참조)이 같은 값을 쓴다.
#pragma once

// (1 + 황금비) / 4 = 0.40451을 2^32 고정소수로 적은 것이다. 프레임 번호를 곱하면 넘친 자리가 버려져
// [0, 1)의 자리가 된다. 네 프레임의 합은 황금비만큼이라, 재구성처럼 한 자리를 네 프레임마다
// 추적해도 매 프레임 추적해도 만나는 값이 고르게 퍼진다.
#define VOLUMETRIC_CLOUD_TRACE_NOISE_STEP 1737350766u
