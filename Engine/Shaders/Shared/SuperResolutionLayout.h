// temporal super resolution 셰이더와 C++ 어댑터가 함께 쓰는 값이다(Docs/Design/Renderer 54.2절).
#pragma once

// SuperResolutionConstants::tsrFlags.x의 bit다.
// 이력이 없다(처음·카메라 cut).
#define SUPER_RESOLUTION_FLAG_CAMERA_CUT 1
// 장면 velocity 텍스처가 있다. 없으면 모두 정적이다.
#define SUPER_RESOLUTION_FLAG_VELOCITY 2
// 깜박임을 좁게 판정한다(render.tsr.rejection.mode 0).
#define SUPER_RESOLUTION_FLAG_RESPONSIVE 4
// UpdateHistory가 먼 이웃 대신 가까운 모서리를 읽는다(품질 2 이상).
#define SUPER_RESOLUTION_FLAG_MOVED_SAMPLES 8
// RGBA16Float 이력이지만 알파를 옮기지 않는다(알파는 늘 1).
#define SUPER_RESOLUTION_FLAG_OPAQUE_ALPHA 16
// 공간 AA 이동량 텍스처가 있다.
#define SUPER_RESOLUTION_FLAG_ANTI_ALIASING 32
// guide 이력은 있지만 깜박임 이력이 없다(깜박임 판정을 새로 켰다).
#define SUPER_RESOLUTION_FLAG_FLICKER_RESET 64
// 합성하지 않은 반투명 텍스처가 있다(54.3절).
#define SUPER_RESOLUTION_FLAG_TRANSLUCENCY 128
// 반투명을 합성해도 장면 알파를 그대로 둔다(alpha holdout view).
#define SUPER_RESOLUTION_FLAG_PASSTHROUGH_ALPHA 256
// 재투영 field(jacobian·경계 텍스처)가 있다(54.4절 3항).
#define SUPER_RESOLUTION_FLAG_FIELD 512
// 되살릴 오래된 이력이 있다(54.4절 4항).
#define SUPER_RESOLUTION_FLAG_RESURRECTION 1024
// 가는 물체 판정(54.5절)이 GBuffer의 shading model을 읽는다. 없으면(Forward+) 깊이만 본다.
#define SUPER_RESOLUTION_FLAG_GBUFFER 2048
// 가는 물체로 보는 머티리얼에 머리카락을 더한다, 조명을 받는 모두로 넓힌다.
#define SUPER_RESOLUTION_FLAG_THIN_HAIR 4096
#define SUPER_RESOLUTION_FLAG_THIN_ALL 8192
// 보통 머티리얼도 찾되, 둘레로 번지지 않게 푼다.
#define SUPER_RESOLUTION_FLAG_THIN_VARYING 16384
// 반투명이 가린 자리는 푸는 정도를 줄인다.
#define SUPER_RESOLUTION_FLAG_THIN_TRIM 32768
// 이번 화면이나 읽는 이력이 렌즈 왜곡한 화면이다.
#define SUPER_RESOLUTION_FLAG_LENS 65536

// 줄이기 마스크 x의 bit다. 32(애니메이션 AA 끄기)는 TS5 자리다.
#define SUPER_RESOLUTION_MASK_OFFSCREEN 1
#define SUPER_RESOLUTION_MASK_DISOCCLUDED 2
#define SUPER_RESOLUTION_MASK_PIXEL_ANIMATION 4
#define SUPER_RESOLUTION_MASK_HOLE_FILLED 8
// 되살릴 이력의 자리가 화면 밖이다(54.4절 4항).
#define SUPER_RESOLUTION_MASK_RESURRECTION_OFFSCREEN 16

// 버림 마스크 w의 bit다: 앞 이력이 이어진다(새로 드러나지 않았다), 되살린 이력을 쓴다, 가렸던 물체의 벡터로 구멍을
// 채웠다(jacobian을 쓰지 않는다).
#define SUPER_RESOLUTION_REJECTION_CONTINUES 1
#define SUPER_RESOLUTION_REJECTION_RESURRECTED 2
#define SUPER_RESOLUTION_REJECTION_HOLE_FILLED 4

// 음영 비교·깜박임 타일 한 변과 버리는 가장자리다. 한 타일은 가운데 26 × 26 화소를 쓴다.
#define SUPER_RESOLUTION_TILE_SIZE 32
#define SUPER_RESOLUTION_TILE_OVERSCAN 3
#define SUPER_RESOLUTION_TILE_OUTPUT 26
#define SUPER_RESOLUTION_GROUP_SIZE 8
