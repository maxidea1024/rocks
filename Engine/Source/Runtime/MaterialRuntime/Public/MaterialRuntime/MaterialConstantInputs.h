#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Vector4.h>
#include <MaterialRuntime/MaterialTextureExtent.h>
#include <MaterialSchema/MaterialParameterInfo.h>

// 상수 평가의 입력이다(Docs/Design/MaterialSystem 9.4절 MS4a). 모두 빌린다(평가 동안 살아 있어야
// 한다).
namespace rocks::material {

struct MaterialConstantInputs {
    // 파라미터 값 표다(Material::parameters 순 — artifact parameters가 이 번호로 잇는다). 지금은
    // 머티리얼 기본값이고 인스턴스 override 평탄화는 MS6이 같은 순서로 준다.
    Span<const MaterialParameterInfo> parameters;
    // artifact 텍스처 slot마다 크기다(slot 순, 수가 slot 수와 같아야 한다 — 텍스처가 없는 slot은
    // {0, 0, 0}을 넣는다).
    Span<const MaterialTextureExtent> textures;
    // artifact 주인 profile 번호(MaterialReferenceTables::subsurfaceProfiles 순)마다 렌더러 profile
    // 표 행이다 (Renderer 32.6.5절 — override가 있으면 모든 칸이 override 행). SubsurfaceProfile
    // 명령의 번호가 이 표 밖이면 평가 실패다(profile을 주지 않는 쪽 — UI 머티리얼 표 — 가 이 연산을
    // 만나면 크게 실패한다).
    Span<const uint32> subsurfaceProfileRows;
    // 머티리얼에 profile이 없을 때(DefaultSubsurfaceProfileReference)의 행이다(override 행 또는 0 —
    // 기본 skin).
    uint32 defaultSubsurfaceProfileRow = 0;
    // 비지 않으면 parameters의 숫자 값(defaults) 대신 쓴다(Renderer 51.9.7절 — view만의 값으로
    // 그리는 후처리 머티리얼). 수가 parameters와 같아야 한다(다르면 평가 실패).
    Span<const Vec4d> parameterValues = {};
    // artifact 주인 toon profile 번호(MaterialReferenceTables::toonProfiles 순)마다 렌더러 toon
    // profile 표 행이다(ToonShading 4.2절 — override가 있으면 모든 칸이 override 행). 규칙은
    // subsurfaceProfileRows와 같다.
    Span<const uint32> toonProfileRows = {};
    // artifact 주인 specular profile 번호(MaterialReferenceTables::specularProfiles 순)마다 렌더러
    // specular profile 표 행이다(LayeredSurface 12.3절). 규칙은 toonProfileRows와 같다.
    Span<const uint32> specularProfileRows = {};
};

} // namespace rocks::material
