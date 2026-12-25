// mesh 입자 정점 입력 타입 PlumeMesh의 소스다(Docs/Design/Renderer 53.13c절 FU13c — UE NiagaraMeshVertexFactory).
// 정점은 정적 메시의 것이고 instance 하나가 입자 하나다. 정적 메시 소스와 같은 계약 함수를 주고, 메시 → 월드 변환만
// 입자 것으로 바꾼다(STATIC_MESH_PARTICLE). 두 번 include하는 까닭은 PlumeSpriteVertexInput.rsh와 같다.
#if defined(VERTEX_INPUT_DECLARE_SUPPLY)
#define MATERIAL_SUPPLY_PARTICLE 1
#define MATERIAL_SUPPLY_PARTICLE_MESH 1
#else
#pragma once

// 입자 변환에 카메라를 보는 facing이 있어 위치 전용 pass를 쓰지 않는다(53.13c절 4).
#if !VERTEX_INPUT_MATERIAL_PASS
#error "the particle vertex inputs only support material passes"
#endif

#define STATIC_MESH_PARTICLE 1
#include "/Engine/Private/VertexInput/StaticMeshVertexInput.rsh"
#endif
