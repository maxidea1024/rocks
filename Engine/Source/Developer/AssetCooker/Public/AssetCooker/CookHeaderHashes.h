#pragma once

#include <AssetCooker/CookConfig.h>

// 쿠킹 매니페스트 머리의 설정 해시 셋이다(Docs/Design/AssetSystem 22.4절 1 — asset-cook과 에디터
// 원천 매니페스트가 같은 계산을 쓴다).
namespace rocks {

// 매니페스트 머리 profileSettings·cookSettings·engineContentSettings 값이다. 로더는 패키지
// Summary의 profileSettings를 이 값과 대조하고, 부분 쿠킹 병합·쿠킹 키도 이 값을 쓴다.
struct CookHeaderHashes {
    ContentHash profileSettings{};
    ContentHash cookSettings{};
    ContentHash engineContentSettings{};
};

// 세 설정의 해시를 한 번에 계산한다(HashTargetProfile·HashCookSettings·HashEngineContentSettings).
// 쿠킹 머리를 만드는 곳(asset-cook 요청, MakeEditorSourceManifest)은 이 함수만 써서 둘이 어긋나지
// 않게 한다.
//
// 예:
//   auto hashes = HashCookHeader(context, profile, settings, engineContent);
//   if (!hashes) { return hashes.Error(); }
//   request.profileSettings = hashes.Value().profileSettings;
//
// 오류: 타입 미등록 NotFound, 할당 실패는 그 오류다(처음 실패한 해시의 오류).
ROCKS_ASSETCOOKER_API Result<CookHeaderHashes>
HashCookHeader(const CookConfigContext& context, const TargetProfile& profile,
               const CookSettings& settings, const EngineContentSettings& engineContent) noexcept;

} // namespace rocks
