#pragma once

#include <MaterialCompiler/MaterialTargetField.h>
#include <MaterialCompiler/MaterialTranslationTarget.h>
#include <MaterialSchema/MaterialQualityLevel.h>
#include <ShaderCore/ShaderFormatFacts.h>
#include <TargetProfiles/TargetProfile.h>

// 쿠킹 번역 대상이다(Docs/Design/MaterialSystem 12.8절 MS3c "번역 대상"·MS3d3 3·4단계).
//
// 사용 예:
//   const MaterialTranslationTarget target = MakeMaterialTranslationTarget(quality, facts);
//   if (SameConsultedTarget(earlier, target, value.consultedTarget)) { /* 결과 공유 */ }
namespace rocks {

struct TargetProfile;

// (품질, 형식 사실)의 번역 대상이다: isMobile·isPc·isConsole = 형식 platformClasses 비트(셋이 서로
// 독립 — MSR18), maxSamplers = limits.samplers(0이면 기본값), 프로필 기능·굽기·모바일 흉내는 UE
// 기본값(끔)이다(프로필 필드가 생길 때까지). 프로젝트 셰이더
// 설정과 표면 저장 방식은 MakeMaterialCookTarget이 채운다.
ROCKS_MATERIALCOOK_API material::MaterialTranslationTarget
MakeMaterialTranslationTarget(material::MaterialQualityLevel quality,
                              const shader::ShaderFormatFacts& facts) noexcept;

// 쿠킹할 대상이다: 위 값에 프로필의 셰이더 설정(Renderer 32.4절 RS9a2)과 표면 저장 예산을 더한다.
// renderPaths(ShaderRenderPathBits)에 DeferredLayered가 있고 형식이 기능 adaptiveSurface를 가지면
// Adaptive이고 예산은 layeredBytesPerPixel·layeredClosuresPerPixel이다. 아니면 Blendable이다
// (LayeredSurface 8.4절 LS2g2).
ROCKS_MATERIALCOOK_API material::MaterialTranslationTarget
MakeMaterialCookTarget(material::MaterialQualityLevel quality,
                       const shader::ShaderFormatFacts& facts, const ShaderSettings& settings,
                       uint32 renderPaths) noexcept;

// 두 대상이 mask(번역이 읽은 칸 — consultedTarget)의 칸에서 모두 같은가(같으면 같은 번역 결과다 —
// 8.5절 공유).
ROCKS_MATERIALCOOK_API bool SameConsultedTarget(const material::MaterialTranslationTarget& left,
                                                const material::MaterialTranslationTarget& right,
                                                material::MaterialTargetFieldMask mask) noexcept;

} // namespace rocks
