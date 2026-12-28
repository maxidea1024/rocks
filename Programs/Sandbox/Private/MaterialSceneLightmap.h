#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/RenderLightmapTexelMark.h>
#include <RenderData/RenderReflectionCaptureDesc.h>
#include <RenderData/RenderStaticLightingDesc.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/LightmapDensitySettings.h>

#include "MaterialSceneDecals.h"

// 장면 LM(구운 라이트맵 — Docs/Design/Renderer 30.6.5절 RS7e1)이다. 장면 SC와 같은 카메라와 벽
// 둘(M_LitConstant)에서 왼쪽은 고품질, 오른쪽은 저품질 계수를 읽는다. 첫 프레임은 태양이 직접광을
// 구운 표시를 달아 벽에 라이트맵만 남고, 화소를 CPU
// 디코딩(StaticLighting/Lightmap/LightmapDecode.h)과 대조한다. 둘째 프레임은 태양이 그림자 채널을
// 받은 Stationary 광원이라 라이트맵에 태양 × 구운 mask가 더해진다(30.6.7절 RS7e2b). 오른쪽 벽은 그
// 채널이 없어 완전히 가려진 것으로 본다. Unbaked 프레임은 라이트맵 없이 다시 놓아 태양이 벽을
// 비춘다(둘째 프레임의 기준이기도 하다). 그 뒤 한 프레임은 머티리얼이
// 읽는 라이트맵 UV를, 끝의 두 프레임은 편집 보기 모드 Lightmap Density(Ignis 14.19.3절)를 본다.
//
// 그 사이의 다섯 프레임은 아래 반구만 빛나는 sky light를 더한다(30.6.9절 RS7e2d). SkyBaked는 확산이
// 라이트맵에 구워진 상태라 나머지의 기준이다. SkyDynamic은 지금까지의 길로, SkyUnoccluded,
// SkyRecaptured, SkyOccluded는 라이트맵 표본이 확산을 더한다. 왼쪽 벽만 하늘 가림이 있다.
//
// Capture·SkyEmptySlots·SkyMixed 프레임은 반사를 구운 조명과 섞는다(30.6.8절 RS7e3 — 그 앞의
// 프레임은 섞기를 끈다). 벽마다 한 가지 색 cube인 capture가 있어, 섞은 반사 ÷ 섞지 않은 반사가 곧
// 배율(간접 조도 ÷ capture 평균 밝기)이다. Occlusion·Sun 네 프레임은 벽 앞에 선반을 놓고 화면 AO를
// 켜서 ambientOcclusionStaticFraction 0과 1을 견준다.
namespace sandbox {

// voxel 확산 GI를 켠 프레임에서 라이트맵 화소가 어떻게 되는가다(30.6.5절).
enum class LightmapSceneVoxelGi : rocks::uint8 {
    // voxel GI가 확산 간접광을 맡아 라이트맵이 꺼진다.
    ReplacesLightmap,
    // voxel GI를 그리지 못하거나(잘못된 설정, 장치 능력) 라이트맵 화소가 읽지 않아(GLES
    // Forward+) 그대로 남는다.
    KeepsLightmap
};

enum class LightmapSceneFrame : rocks::uint8 {
    Baked,
    // voxel 확산 GI를 켠다. 라이트맵이 꺼지거나, GI를 그리지 못하면 남는다(30.6.5절).
    BakedWithVoxelGi,
    Masked,
    SkyBaked,
    SkyDynamic,
    SkyUnoccluded,
    // SkyUnoccluded와 같고 하늘 장면 capture를 이 프레임에 다시 찍는다. 조도 텍스처가 view 사이에
    // 바뀌어도 라이트맵 표본이 새 값을 읽어야 한다(30.6.12절).
    SkyRecaptured,
    SkyOccluded,
    // 왼쪽 capture만 있다.
    CaptureLeft,
    // 오른쪽 capture를 더한다(capture 배열과 평균 밝기 버퍼가 커진다).
    CaptureBoth,
    // 섞기를 끈다.
    CapturePlain,
    // capture의 원본이 모두 맞지 않아 slot이 비고, SkyOccluded의 하늘이 있다.
    SkyEmptySlots,
    // capture를 지운다.
    SkyMixed,
    // 화면 AO를 켜고 구운 조명에 곱하는 비율이 0이다.
    OcclusionKept,
    // 비율이 1이다.
    OcclusionApplied,
    // 같은 두 프레임에 Masked의 태양을 더한다.
    SunOcclusionKept,
    SunOcclusionApplied,
    Unbaked,
    // 벽의 머티리얼이 라이트맵 UV를 발광으로 낸다. 왼쪽 벽만 라이트맵이 있다.
    LightmapUvs,
    // 편집 보기 모드 Lightmap Density다. 왼쪽 벽은 atlas, 오른쪽 벽은 굽지 않은 해상도로 밀도를
    // 재고, 선반은 라이트맵을 받지 않는다. 오른쪽 벽은 비스듬하다.
    LightmapDensity,
    // 왼쪽 벽은 WPO, 오른쪽 벽은 마스크 머티리얼(최대를 넘는 밀도)로 그리고 선반을 고른다. 다층
    // 콘텐츠에는 마스크 머티리얼이 없어 두 벽이 모두 WPO다.
    LightmapDensityMaterial,
    // 편집 보기 모드 Stationary Light Overlap이다(MaterialSceneLightOverlap.h). 물체는
    // LightmapDensityMaterial의 것이다. 앞 둘은 광원 목록이 없다.
    LightOverlapEmpty,
    LightOverlapEmptyAgain,
    LightOverlap,
    // 편집 보기 모드 Lightmap Texels다(Ignis 14.19.6절). 벽마다 다른 atlas의 상태를 칠하고, 고른
    // 선반은 구웠지만 atlas에 자리가 없는 물체의 상태를 칠한다.
    LightmapTexels,
    // 목록을 다시 보내지 않는다. 앞 프레임에 올린 버퍼를 쓴다.
    LightmapTexelsKept,
    // 오른쪽 벽의 atlas만 다른 상태로 다시 보낸다. 왼쪽 벽은 "모름"이다.
    LightmapTexelsReplaced,
    Count
};

inline constexpr rocks::uint32 LightmapSceneFrameCount =
    static_cast<rocks::uint32>(LightmapSceneFrame::Count);

// 0은 왼쪽 벽(고품질), 1은 오른쪽 벽(저품질)이다.
inline constexpr rocks::uint32 LightmapSceneSideCount = 2;
// atlas 가로와 세로(색 절반 + 방향 절반)다.
inline constexpr rocks::uint32 LightmapSceneAtlasSize = 16;

// 두 벽이 같이 쓰는 계수 텍스처 texel이다(품질마다 되돌리기 쌍이 다르다). 벽이 쓰는 자리 밖은 다른
// 값이라 자리 계산이 틀리면 색이 달라진다.
bool FillLightmapSceneTexels(rocks::Array<rocks::Color>& texels) noexcept;
// 두 벽이 같이 쓰는 정적 그림자 texel이다(크기는 계수 텍스처와 같다).
bool FillLightmapSceneShadowTexels(rocks::Array<rocks::Color>& texels) noexcept;
// 왼쪽 벽이 쓰는 하늘 가림 texel이다(크기는 계수 텍스처와 같다).
bool FillLightmapSceneSkyTexels(rocks::Array<rocks::Color>& texels) noexcept;
// atlas는 호출자가 채운다.
rocks::render::RenderStaticLightingDesc LightmapSceneLighting(rocks::uint32 side) noexcept;
rocks::render::RenderLightDesc LightmapSceneSun(LightmapSceneFrame frame) noexcept;
rocks::render::ViewDesc MakeLightmapSceneView(rocks::render::RenderPath path,
                                              LightmapSceneFrame frame) noexcept;
// 벽 하나를 비추는 지정 cube capture다. cubemap은 호출자가 채운다.
rocks::render::RenderReflectionCaptureDesc LightmapSceneCapture(rocks::uint32 side,
                                                                LightmapSceneFrame frame) noexcept;
// 원본 cube의 색이다. 두 벽의 반사 배율이 모두 1에서 멀어지는 밝기다.
rocks::Vec3 LightmapSceneCaptureColor(rocks::uint32 side) noexcept;
// 왼쪽 벽에서 카메라 쪽으로 나온 선반(cube 메시)이다.
rocks::Mat4d LightmapSceneShelf() noexcept;
// 하늘 프레임이 아니면 sky light가 없다.
rocks::render::RenderSkyLightDesc LightmapSceneSky(LightmapSceneFrame frame) noexcept;

// Lightmap Density 프레임인가다.
bool IsLightmapDensityFrame(LightmapSceneFrame frame) noexcept;
// Stationary Light Overlap 프레임인가다.
bool IsLightOverlapFrame(LightmapSceneFrame frame) noexcept;
// Lightmap Texels 프레임인가다.
bool IsLightmapTexelFrame(LightmapSceneFrame frame) noexcept;
// 그 프레임에서 side 벽의 atlas texel (x, y)의 상태다. 여섯 상태가 모두 나온다.
rocks::render::RenderLightmapTexelMark LightmapSceneTexelMark(LightmapSceneFrame frame,
                                                              rocks::uint32 side, rocks::uint32 x,
                                                              rocks::uint32 y) noexcept;
// 위의 상태를 렌더러가 받는 낱말로 묶는다.
bool FillLightmapSceneTexelMarks(rocks::Array<rocks::uint32>& words, LightmapSceneFrame frame,
                                 rocks::uint32 side) noexcept;
// 선반이 받았을 해상도와 물체의 상태다.
rocks::render::RenderUnbuiltLightmapDesc LightmapSceneShelfTexels() noexcept;
// 두 벽의 밀도가 이상값의 양쪽에 놓이는 기준값이다.
rocks::render::LightmapDensitySettings LightmapSceneDensitySettings() noexcept;
// 라이트맵이 없는 오른쪽 벽의 해상도다.
rocks::render::RenderUnbuiltLightmapDesc
LightmapSceneUnbuiltLightmap(LightmapSceneFrame frame) noexcept;
// 밀도 프레임의 왼쪽 벽이 쓰는 atlas 자리다. 가로와 세로의 texel 수가 다르다.
rocks::Vec4 LightmapSceneDensityScaleBias() noexcept;
// 비스듬히 보이게 돌린 오른쪽 벽이다.
rocks::Mat4d LightmapSceneTurnedWall() noexcept;

// 다층 저장의 확산색으로 비춘 빛 lit을 저장하기 전의 색 diffuse로 비춘 값으로 되돌린다. 저장한 색은
// 감마 2의 7·7·6 bit이고, 화소마다 다른 잡음이 이웃한 두 값 가운데 하나를 고른다
// (LayeredSurfaceTypes.rsh). expected는 저장하기 전의 색으로 셈한 빛이고, 고른 값을 찾는 데만 쓴다.
rocks::Vec3d RestoreLayeredDiffuse(const rocks::Vec3d& lit, const rocks::Vec3d& expected,
                                   const rocks::Vec3d& diffuse) noexcept;

// frames는 프레임마다의 장면 색(RGBA16F, SpecifiedCaptureSceneSize)이다. readsMasks는 그 view가
// 구운 mask를 읽었는가다(RenderViewResult::readsStaticShadows). 읽지 못하는 형식에서는 태양이 동적
// 그림자로 벽을 모두 비춘다. readsSkyOcclusion은 그 형식·경로의 셰이더가 하늘 가림을 읽는가다.
// layered는 다층 저장으로 그렸는가다. 저장한 확산색으로 비춘 빛은 RestoreLayeredDiffuse로 되돌린다.
void CheckLightmapScene(const rocks::Array<rocks::Array<rocks::uint8>>& frames, bool deferred,
                        bool layered, bool readsMasks, bool readsSkyOcclusion,
                        LightmapSceneVoxelGi voxelGi, DecalCheck check) noexcept;

} // namespace sandbox
