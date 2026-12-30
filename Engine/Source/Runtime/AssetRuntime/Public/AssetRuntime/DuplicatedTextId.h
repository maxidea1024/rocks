#pragma once

#include <Core/Containers/Span.h>
#include <Core/Guid.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

// 에셋 복제 사본의 에셋 문구(Localized Text) 새 id다(Docs/Design/LevelPackage/
// 04-CookDuplicateReferences.ko.md 4.2절 LZ5c2a2, Docs/Design/Localization 6.4절 "LZ5c2 구현
// 규칙"). 복제 쓰기(패키지 그래프 — PackageWriter)와 값 그래프 본문(레벨·Prefab 복제 hook)·프리팹
// override payload가 같은 함수로 id를 바꾼다. 사본 id와 옛 id에서 파생하므로 테이블 없이도 한 사본
// 안 같은 옛 id는 같은 새 id이고, 묶음 복제 기록 hook이 다시 센 값과 실제 사본이 같다. text-fix-ids
// `--apply`의 제자리 재발급(7.3절 "LZ5c3e2b1 구현 규칙")은 같은 값을 고른 id에만
// 준다(DeriveChosenTextId).
//
// 사용 예(복제 hook — 사본 본문 인코딩):
//   const Guid fresh = DeriveDuplicatedTextId(copy, text.id);
// 사용 예(제자리 재발급 — 고른 id만):
//   const Guid next = DeriveChosenTextId(self, chosen, text.id); // chosen에 없으면 text.id
namespace rocks {

// 파생 도메인 이름이다(World::DuplicatedEntityDomain과 같은 꼴 — 값을 바꾸면 같은 원본·같은 사본
// id의 복제 결과가 달라진다).
inline constexpr StringView DuplicatedTextDomain = "Rocks.Asset.DuplicatedText.v1";

// 사본 copy의 옛 에셋 문구 id old에 대한 새 id다(DeriveGuid(DuplicatedTextDomain, copy, old) —
// null일 확률은 2^-128이라 따로 보지 않는다, ContentHashing DeriveGuid). copy·old가 null이어도
// 계산은 하지만 부르는 쪽은 null을 넘기지 않는다(복제 사본 id와 Localized id는 null이 아니다). 어느
// 스레드에서나 부른다.
ROCKS_ASSETRUNTIME_API Guid DeriveDuplicatedTextId(AssetId copy, Guid old) noexcept;

// chosen이 고른 id 목록 꼴(GuidLess 엄격 오름차순 — 중복 없음, null 없음)인지다. 빈 목록도
// 맞다. 필터를 받는 쓰기(writer reissueTextIds·WorldBodyRewrite textIds·override 재발급)가
// 들어올 때 본다. 어느 스레드에서나 부른다.
//
// 사용 예:
//   if (!IsChosenTextIdList(options.reissueTextIds)) { return InvalidArgument; }
ROCKS_ASSETRUNTIME_API bool IsChosenTextIdList(Span<const Guid> chosen) noexcept;

// owner 에셋의 에셋 문구 id id를 고른 목록 chosen으로 거른 새 id다(7.3절 "LZ5c3e2b1 구현 규칙").
// chosen이 비면 복제와 같이 모든 id가 DeriveDuplicatedTextId(owner, id)다. 아니면 chosen(꼴은
// IsChosenTextIdList — 부르는 쪽이 미리 본다)에 든 id만 그 값이고 나머지는 id 그대로다. 이진
// 탐색이라 할당하지 않는다. 어느 스레드에서나 부른다.
//
// 사용 예(본문 인코딩 hook — 복제는 빈 목록):
//   return Result<Guid>::Success(DeriveChosenTextId(rewrite.textCopy, rewrite.textIds, id));
ROCKS_ASSETRUNTIME_API Guid DeriveChosenTextId(AssetId owner, Span<const Guid> chosen,
                                               Guid id) noexcept;

} // namespace rocks
