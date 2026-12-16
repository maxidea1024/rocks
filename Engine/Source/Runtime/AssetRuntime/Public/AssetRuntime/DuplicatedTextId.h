#pragma once

#include <Core/Guid.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

// 에셋 복제 사본의 에셋 문구(Localized Text) 새 id다(Docs/Design/LevelPackage/
// 04-CookDuplicateReferences.ko.md 4.2절 LZ5c2a2, Docs/Design/Localization 6.4절 "LZ5c2 구현
// 규칙"). 복제 쓰기(패키지 그래프 — PackageWriter)와 값 그래프 본문(레벨·Prefab 복제 hook)·프리팹
// override payload가 같은 함수로 id를 바꾼다. 사본 id와 옛 id에서 파생하므로 표 없이도 한 사본 안
// 같은 옛 id는 같은 새 id이고, 묶음 복제 기록 hook이 다시 센 값과 실제 사본이 같다.
//
// 사용 예(복제 hook — 사본 본문 인코딩):
//   const Guid fresh = DeriveDuplicatedTextId(copy, text.id);
namespace rocks {

// 파생 도메인 이름이다(World::DuplicatedEntityDomain과 같은 꼴 — 값을 바꾸면 같은 원본·같은 사본
// id의 복제 결과가 달라진다).
inline constexpr StringView DuplicatedTextDomain = "Rocks.Asset.DuplicatedText.v1";

// 사본 copy의 옛 에셋 문구 id old에 대한 새 id다(DeriveGuid(DuplicatedTextDomain, copy, old) —
// null일 확률은 2^-128이라 따로 보지 않는다, ContentHashing DeriveGuid). copy·old가 null이어도
// 계산은 하지만 부르는 쪽은 null을 넘기지 않는다(복제 사본 id와 Localized id는 null이 아니다). 어느
// 스레드에서나 부른다.
ROCKS_ASSETRUNTIME_API Guid DeriveDuplicatedTextId(AssetId copy, Guid old) noexcept;

} // namespace rocks
