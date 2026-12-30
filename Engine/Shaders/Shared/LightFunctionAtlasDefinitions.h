// 광원 함수 atlas 번호다(Docs/Design/Renderer 32.14.7절 RS9e4 — UE
// r.LightFunctionAtlas.SlotResolution 128, 광원 정보 float4 다섯).
// HLSL(Lighting/LightFunction.rsh·LightFunctionAtlasRender.rsf)은 전처리 정의로, C++
// 렌더러(Renderer/LightFunctionAtlas.h)는 상수 대조(static_assert)로 같은 값을 쓴다.
#pragma once

// slot 한 변(px)이다. slot은 광원 profile atlas slice 하나의 왼쪽 위다.
#define LIGHT_FUNCTION_ATLAS_SLOT_RESOLUTION 128
// 광원 하나의 광원 함수 정보 float4 수다(forward 광원 데이터 뒤 — 칸 7.w가 시작 번호).
#define LIGHT_FUNCTION_INFO_FLOAT4_COUNT 5
