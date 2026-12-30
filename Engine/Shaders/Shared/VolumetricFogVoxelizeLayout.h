// 볼륨 머티리얼 voxel화 atlas 배치다(Docs/Design/Renderer 40.5i절 VF5). atlas 한 행에 격자 x 폭
// tile을 floor(최대 폭 ÷ 격자 x)개 놓고 slice 번호 순으로 채운다.
// HLSL(Fog/VolumetricFogVoxelizeCommon.rsh)은 전처리 정의로, C++
// 렌더러(Renderer/VolumetricFogVoxelize.h)는 상수 대조(static_assert)로 같은 값을 쓴다.
#pragma once

// atlas 최대 폭(texel)이다.
#define VOLUMETRIC_FOG_VOXEL_ATLAS_MAX_WIDTH 4096
// 인스턴스·slice 하나의 사각형 정점 수(삼각형 둘)다.
#define VOLUMETRIC_FOG_VOXEL_QUAD_VERTICES 6
// MeshDraw.drawFlags bit(C++ MeshDrawFlagObjectRow)다. instanceListOffset이 인스턴스 번호 목록의
// 자리가 아니라 물체 하나의 GPU Scene 행 번호다(ribbon·mesh 입자의 Volume 머티리얼 —
// Renderer 53.13d절).
#define MESH_DRAW_FLAG_OBJECT_ROW 64
