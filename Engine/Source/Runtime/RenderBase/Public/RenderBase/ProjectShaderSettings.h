#pragma once

#include <Base/Types.h>

namespace rocks::render {

// 프로젝트가 쿠킹할 때 정한 셰이더 설정이다(대상 프로필 shaderSettings — Docs/Design/Renderer
// 53.1절 FU1). 머티리얼 셰이더가 이 값으로 컴파일돼 있으므로 렌더러도 같은 값으로 연다. 다르면 그
// 머티리얼을 그리지 않는다.
struct ProjectShaderSettings {
    // ClearCoat 아래 층의 법선을 따로 쓴다(UE r.ClearCoatNormal).
    bool clearCoatBottomNormal = false;
    // Eye 홍채의 법선을 따로 쓴다(UE r.EyeShading.IrisNormal 자리).
    bool irisNormal = false;
    // Forward+ base pass가 screen-space 반사를 읽는다(UE r.Mobile.ScreenSpaceReflections).
    bool forwardScreenSpaceReflections = false;
    // 구운 조명을 읽는다(UE r.AllowStaticLighting — Renderer 30.6.4절). 거짓이면 라이트맵 셰이더가
    // 쿠킹되지 않았으므로 장면 연결이 구운 조명을 쓰지 않는다
    // (RenderSceneConnection::SetStaticLighting).
    bool allowStaticLighting = true;

    bool operator==(const ProjectShaderSettings&) const noexcept = default;
};

// 쿠킹 매니페스트 헤더의 비트(CookedManifest::shaderSettings — CookedManifestShaderSetting*)를
// 푼다.
//
// 사용 예:
//   startup.project = render::ProjectShaderSettingsFrom(assets.Manifest().shaderSettings);
ROCKS_RENDERBASE_API ProjectShaderSettings
ProjectShaderSettingsFrom(uint32 manifestShaderSettings) noexcept;

// 프로젝트가 정적 메시 거리장을 쿠킹했는지다(대상 프로필 meshDistanceFields — Docs/Design/Renderer
// 37.5a절). 셰이더 설정이 아니므로 ProjectShaderSettings에 두지 않는다. 거짓이면 Radia를 쓸 수
// 없다.
//
// 사용 예:
//   const bool fields = render::MeshDistanceFieldsCooked(assets.Manifest().shaderSettings);
ROCKS_RENDERBASE_API bool MeshDistanceFieldsCooked(uint32 manifestShaderSettings) noexcept;

} // namespace rocks::render
