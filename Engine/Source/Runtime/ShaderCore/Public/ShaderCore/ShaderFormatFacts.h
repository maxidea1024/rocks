#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>
#include <ShaderCore/ShaderFormatTypes.h>

// 셰이더 형식 사실이다(Docs/Design/ShaderSystem 12.2.1절 SSD5·SSD25, UE FShaderTarget·
// FStaticShaderPlatform 질의의 셰이더 쪽 대응).
//
// 셰이더 타입·정점 입력 타입의 거르기 함수가 읽는 형식 값의 묶음이다. 쿠커와 Development 공급자는
// 형식 정의에서(ShaderCompilerCommon MakeShaderFormatFacts), 런타임은 셰이더 라이브러리 머리에서
// (ShaderLibraryView::Facts) 채운다. 그래서 같은 형식이면 두 쪽 값이 같다(거르기 결정성 — 12.2절).
//
// 사용 예(거르기 함수):
//   bool ShouldCompile(VertexInputTypeId, uint32 permutationId,
//                      const ShaderFormatFacts& format) noexcept {
//       return format.backend != ShaderBackend::OpenGL || permutationId == 0;
//   }
namespace rocks::shader {

struct ShaderFormatFacts {
    // 형식 id(NUL 종료, 남는 byte는 0)다. SetShaderFormatFactsId로 채운다.
    char formatId[MaxShaderFormatIdBytes] = {};
    ShaderBackend backend = ShaderBackend::D3D12;
    // 셰이더 모델(형식 정의 compiler.shaderModel)이다.
    ShaderVersion shaderModel;
    // 단계별 상한(형식 정의 limits 그대로)이다.
    ShaderFormatLimits limits;
    // ShaderFeatureBits다.
    uint32 features = 0;
    // ShaderDeviceRequirementBits다.
    uint32 deviceRequirements = 0;
    // ShaderPlatformClassBits다(형식 정의 platformClass — 16.5절 SSD89).
    uint32 platformClasses = 0;
    // 기능 등급(형식 정의 capabilityTier — 12.1절 개정 73)이다.
    ShaderCapabilityTier capabilityTier = ShaderCapabilityTier::Mobile;
    // 쿠킹한 렌더 경로(ShaderRenderPathBits — 개정 75, 프로젝트 쿠킹 설정)다. 기본은 Forward+다.
    uint32 renderPaths = ShaderRenderPathForwardPlus;
    // dual-source 블렌드를 쓰는 형식이다(형식 정의 "dualSourceBlending" — UE DDSPI
    // bSupportsDualSourceBlending, Renderer 32.12절 RS9d1). 참이면 장치 요구가 장치 기능을
    // 보장한다.
    bool dualSourceBlending = false;
    // 구운 정적 조명(라이트맵)을 읽는 base pass 퍼뮤테이션을 컴파일하는가다(프로젝트 설정
    // allowStaticLighting — Renderer 30.6.4절 RS7e1, UE r.AllowStaticLighting). 쿠킹이 설정에서
    // 채운다.
    bool staticLighting = false;
    // 광선이 맞은 자리에서 머티리얼을 평가하는 셰이더를 컴파일하는가다(프로젝트 설정
    // rayHitMaterials — RayScene 8.3.4절, UE r.RayTracing). 쿠킹이 설정에서 채운다.
    bool rayHitMaterials = false;

    StringView FormatId() const noexcept {
        return StringView(formatId);
    }
};

// facts.formatId를 id로 채운다(남는 byte는 0). id가 비었거나 MaxShaderFormatIdBytes - 1 byte를
// 넘거나 [A-Za-z0-9_] 밖 문자가 있으면 false이고 facts를 바꾸지 않는다.
ROCKS_SHADERCORE_API bool SetShaderFormatFactsId(ShaderFormatFacts& facts, StringView id) noexcept;

} // namespace rocks::shader
