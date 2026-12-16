#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/RenderView.h>

// 장면 CL(볼륨 구름 — Docs/Design/Renderer 44.5b절 VC2)이다. 카메라(지면 원점)가 위를 보고, 해가
// 바로 위(대기 광원 0, 대기·sky light 없음)이며, 바닥 1 km·두께 1 km 구름 층(Volume 상수 머티리얼
// M_VolumeConstant)을 그린다. 화면 가운데에 Unlit 상수 상자 하나(높이 500 m)가 구름을 가린다.
// 하늘은 장면 색 0이다.
namespace sandbox {

inline constexpr rocks::uint32 VolumetricCloudSceneRunCount = 2;

// run 종류다: 구름 없음(기준), 구름.
enum class VolumetricCloudSceneMode : rocks::uint8 {
    NoCloud,
    Cloud
};

// 가림 상자 중심(cm)과 반 크기(cm)다.
inline const rocks::Vec3d VolumetricCloudSceneBoxCenter(0.0, 0.0, 50000.0);
inline constexpr double VolumetricCloudSceneBoxHalf = 5000.0;
rocks::render::RenderLightDesc VolumetricCloudSceneSun() noexcept;
// 장면 구름 값이다(머티리얼은 호출자가 넣는다).
rocks::render::RenderVolumetricCloudDesc VolumetricCloudSceneCloud() noexcept;

// run readback이다: 장면 색(RGBA16Float), 추적 결과 둘(RGBA16Float·RG16Float — 구름 run만), view다.
struct VolumetricCloudSceneReadback {
    explicit VolumetricCloudSceneReadback(rocks::Allocator& allocator) noexcept
        : color(allocator), cloudColor(allocator), cloudDepth(allocator) {
    }

    bool present = false;
    VolumetricCloudSceneMode mode = VolumetricCloudSceneMode::NoCloud;
    rocks::IntVec2 size;
    rocks::IntVec2 traceSize;
    rocks::Array<rocks::uint8> color;
    rocks::Array<rocks::uint8> cloudColor;
    rocks::Array<rocks::uint8> cloudDepth;
    rocks::render::RenderView view;
};

using VolumetricCloudSceneCheck = void (*)(bool, const char*) noexcept;

// 두 run을 CPU 참조와 대조한다(44.5b절 장면 CL): (1) 구름 run의 추적 텍스처 표본 텍셀이 CPU 층
// 참조(EvaluateVolumetricCloudLayerReference)와 같다, (2) 하늘 픽셀의 합성 결과가 추적 휘도와
// 같다(배경 0), (3) 상자 픽셀은 구름 없는 run과 같다(깊이 시험), (4) 구름 없는 run의 하늘은 0이다.
void CheckVolumetricCloudScene(
    const VolumetricCloudSceneReadback (&runs)[VolumetricCloudSceneRunCount],
    VolumetricCloudSceneCheck check) noexcept;

} // namespace sandbox
