// 볼륨 구름 재구성의 history 옮기기 값이다(Docs/Design/Renderer 44.5g절 VC8c 15·17). HLSL
// (Fog/VolumetricCloudReconstructCommon.rsh)과 시험(VolumetricCloudTests.cpp)이 같은 값을 쓴다.
#pragma once

// 이웃 추적 텍셀의 가중 exp(−감쇠 × d²)의 감쇠다(d는 추적 텍셀 단위 거리).
#define VOLUMETRIC_CLOUD_RECONSTRUCT_SHIFT_FALLOFF 0.5
// 이웃에서 잰 밝기 변화 가운데 history에 더하는 몫이다. 1이면 네 추적 자리 사이의 어긋남이 자리만
// 옮겨 다니고 줄지 않는다. 0.8이면 고르게 바뀌는 밝기의 점을 1/16로 줄이고 어긋남은 네 프레임마다
// 0.8배가 된다.
#define VOLUMETRIC_CLOUD_RECONSTRUCT_SHIFT_SHARE 0.8
