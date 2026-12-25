// 볼륨 머티리얼 voxel화 PS의 공통 몫이다(Docs/Design/Renderer 40.5i절 VF5·53.13d절 FU13d — UE
// VolumetricFogVoxelization.usf VoxelizePS). 상자(VolumetricFogVoxelizePixel.rsf)와 입자
// 구(VolumetricFogVoxelizeSprite.rsf)가 함께 쓴다. include하는 쪽이 ViewConstants, VolumetricFogCommon.rsh,
// 머티리얼 공통(SurfaceAttributes)을 먼저 include한다.
#ifndef ROCKS_VOLUMETRIC_FOG_VOXELIZE_MEDIUM_RSH
#define ROCKS_VOLUMETRIC_FOG_VOXELIZE_MEDIUM_RSH

// 소멸·발광 상한(UE SampleExtinctionCoefficients·SampleEmissive — 65000)이다.
static const float VolumetricFogVoxelMaxValue = 65000.0;
// 셀 중심 offset이다.
static const float3 VolumetricFogVoxelCellCenter = float3(0.5, 0.5, 0.5);

// 머티리얼 문맥의 SV_Position이다: 셀 중심의 화면 픽셀, 장치 깊이, view 깊이. UE는 볼륨 격자의 texel 좌표를 넣는다
// (차이 FUD42).
float4 VolumetricFogVoxelSvPosition(uint3 cell, float4 clipPosition) {
    const float2 pixel = viewRectMin + (float2(cell.xy) + 0.5) * float(volumetricFogGridSize.w);
    return float4(pixel, clipPosition.z / clipPosition.w, clipPosition.w);
}

// atlas에 더할 (산란, 소멸)·발광이다. mask가 0이면 모양 밖이다.
void VolumetricFogVoxelMedium(SurfaceAttributes surface, float mask, out float4 outScattering,
                              out float4 outEmissive) {
    const float extinction = clamp(surface.subsurfaceColor.r, 0.0, VolumetricFogVoxelMaxValue);
    const float3 emissive = clamp(surface.emissive, 0.0, VolumetricFogVoxelMaxValue);
    outScattering = float4(surface.baseColor * extinction * mask, extinction * mask);
    outEmissive = float4(emissive * mask, 0.0);
}

#endif
