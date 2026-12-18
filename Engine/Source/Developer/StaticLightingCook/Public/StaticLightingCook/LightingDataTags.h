#pragma once

#include <AssetRuntime/AssetTypeHooks.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

// LevelLightingData의 색인 태그다(Docs/Design/Ignis 14.6.9절 IG1c2 — 쿠커가 패키지를 열지 않고 각
// atlas 텍스처의 역할을 안다). 값은 그 텍스처 패키지의 AssetId 표준 문자열이다. 쿠킹 처리기
// (LevelLightingDataCookProcessor)가 이 태그로 프로파일별 의존을 판정한다.
namespace rocks {

// HQ 라이트맵 역할(hqCoefficients·skyOcclusion — IG11의 AO mask도)이다. TargetProfile
// highQualityLightmaps가 거짓이면 쿠킹에서 빠진다.
inline constexpr StringView LightBakeHqTextureTagKey = "LightBake.HqTexture";
// LQ 라이트맵 역할(lqCoefficients)이다. lowQualityLightmaps가 거짓이면 쿠킹에서 빠진다.
inline constexpr StringView LightBakeLqTextureTagKey = "LightBake.LqTexture";
// 정적 그림자 역할(staticShadow)이다. 늘 남는다.
inline constexpr StringView LightBakeShadowTextureTagKey = "LightBake.ShadowTexture";

// LevelLightingData에 태그 hook을 건다: atlas마다 텍스처 참조마다 그 역할 키와 텍스처 패키지
// AssetId(OutermostPackageId)를 낸다. null 참조, 패키지 밖 객체, 저장할 패키지 자신 안의 텍스처는
// 태그가 없다. 같은 쌍은 sink가 하나로 합친다. 부모 타입 hook을 먼저 부른다. state는 쓰지
// 않는다(AssetTypeHookSetup 서명).
//
// 사용 예:
//   Array<AssetTypeHookRegistration> tokens(allocator);
//   if (auto registered = RegisterLevelLightingDataTypeHooks(nullptr, table, tokens); !registered)
//   {
//       return registered;
//   }
//
// 오류: 등록 오류(이미 등록한 타입 AlreadyExists), 할당 실패. 실패하면 tokens에 더한 것이 없다.
// hook 오류: 객체 접근·바깥 끝 조회 오류, 할당 실패. 수명: tokens가 table보다 먼저 사라져야
// 한다(AssetTypeHookTable 계약).
ROCKS_STATICLIGHTINGCOOK_API Result<void>
RegisterLevelLightingDataTypeHooks(void* state, AssetTypeHookTable& table,
                                   Array<AssetTypeHookRegistration>& tokens) noexcept;

} // namespace rocks
