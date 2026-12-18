#pragma once

#include <AssetRuntime/CookedManifest.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

// 쿠킹 매니페스트의 언어별 에셋 판 짝 테이블을 항목으로 다시 짓는다(Docs/Design/Localization 6.5절
// "LZ5d2b 구현 규칙"). 쿠커 게시(CookPublisher::Finish)가 부분 쿠킹 병합까지 끝낸 항목으로
// 부른다 — 테이블은 늘 게시하는 항목의 것이다.
//
// 사용 예:
//   if (auto filled = FillCookedLocalizedVariants(allocator, manifest); !filled) { ... }
//   // manifest.localizedVariants: (원본, "ko", 판) 행들 — 원본 GuidLess·언어 byte 순
namespace rocks {

// manifest.localizedVariants를 비우고 entries의 경로 힌트로 다시 채운다. 경로 힌트가
// `/<마운트>/Localized/<언어>/<나머지>`이고 언어 폴더가 정규화한 번역 언어 태그(Valid)인 항목마다,
// 같은 마운트의 `/<마운트>/<나머지>`와 비교 키(대소문자 무시)가 같은 경로 힌트의 항목을 원본으로
// (원본, 언어 폴더 철자, 판) 행을 넣는다. 원본 항목이 없거나, 비교 키가 같은 항목이 둘 이상이거나,
// 경로 힌트가 논리 경로가 아니거나 판이 아니면 행이 없다(쿠킹 오류는 대상 계산이 냈다). 대표
// 타입이 다른 짝도 행을 넣는다(쓰기 검증 LocalizedVariantType이 거부한다 — 조용히 빼지 않는다).
// entries는 바꾸지 않는다.
//
// 오류: 할당 실패(테이블은 빈다).
ROCKS_ASSETCOOKER_API Result<void> FillCookedLocalizedVariants(Allocator& allocator,
                                                               CookedManifest& manifest) noexcept;

} // namespace rocks
