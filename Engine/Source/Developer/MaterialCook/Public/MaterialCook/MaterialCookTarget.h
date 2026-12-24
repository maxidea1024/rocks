#pragma once

#include <MaterialCompiler/MaterialTargetField.h>
#include <MaterialCompiler/MaterialTranslationTarget.h>
#include <MaterialSchema/MaterialQualityLevel.h>
#include <ShaderCore/ShaderFormatFacts.h>

// 쿠킹 번역 대상이다(Docs/Design/MaterialSystem 12.8절 MS3c "번역 대상"·MS3d3 3·4단계).
//
// 사용 예:
//   const MaterialTranslationTarget target = MakeMaterialTranslationTarget(quality, facts);
//   if (SameConsultedTarget(earlier, target, value.consultedTarget)) { /* 결과 공유 */ }
namespace rocks {

struct TargetProfile;

// (품질, 형식 사실)의 번역 대상이다: isMobile·isPc·isConsole = 형식 platformClasses 비트(셋이 서로
// 독립 — MSR18), maxSamplers = limits.samplers(0이면 기본값), 프로필 기능·굽기·모바일 흉내는 UE
// 기본값(끔)이다(프로필 필드가 생길 때까지). 프로젝트 셰이더 설정도 기본값이다(프로필이 있으면
// 아래 함수를 쓴다 — Renderer 32.4절 RS9a2).
ROCKS_MATERIALCOOK_API material::MaterialTranslationTarget
MakeMaterialTranslationTarget(material::MaterialQualityLevel quality,
                              const shader::ShaderFormatFacts& facts) noexcept;

// 위의 대상에 프로필의 프로젝트 셰이더 설정을 채운 것이다(쿠킹, 조명 굽기, 편집기 진단).
ROCKS_MATERIALCOOK_API material::MaterialTranslationTarget
MakeMaterialTranslationTarget(material::MaterialQualityLevel quality,
                              const shader::ShaderFormatFacts& facts,
                              const TargetProfile& profile) noexcept;

// 두 대상이 mask(번역이 읽은 칸 — consultedTarget)의 칸에서 모두 같은가(같으면 같은 번역 결과다 —
// 8.5절 공유).
ROCKS_MATERIALCOOK_API bool SameConsultedTarget(const material::MaterialTranslationTarget& left,
                                                const material::MaterialTranslationTarget& right,
                                                material::MaterialTargetFieldMask mask) noexcept;

} // namespace rocks
