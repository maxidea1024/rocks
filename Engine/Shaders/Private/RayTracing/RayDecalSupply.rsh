// 히트의 머티리얼이 DBufferTexture 노드로 그 자리에 쌓인 데칼을 읽게 한다(Docs/Design/RayScene 10.15.1절).
// BasePass/MeshPassCommon.rsh가 머티리얼 원문보다 먼저 include한다. pass는 평가하기 전에 RayHitDecals를 채운다.
#pragma once

#include "/Engine/Private/RayTracing/RayDecals.rsh"

static DBufferData RayHitDecals;

#undef MaterialContextDBufferTextureLookup
#define MaterialContextDBufferTextureLookup(c, a0, a1) SelectDBufferValue(RayHitDecals, (uint)(a1))
