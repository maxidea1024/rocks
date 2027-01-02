#pragma once

#include <AssetDatabase/AssetIndex.h>

namespace rocks::asset_index_detail {

// 색인 테이블의 순서다. 음수면 left가 앞이다. 파일 이름은 마운트 안에서 하나뿐이고 마운트마다 키의
// 앞부분이 달라, 경로 순은 같은 것이 없는 순서다.
int CompareIds(AssetId left, AssetId right) noexcept;
// 비교 키만 본다.
int CompareIndexKey(const AssetIndexEntry& left, const AssetIndexEntry& right) noexcept;
// 비교 키, 파일 이름 순이다.
int CompareIndexPath(const AssetIndexEntry& left, const AssetIndexEntry& right) noexcept;
// id만 본다.
int CompareIndexId(const AssetIndexEntry& left, const AssetIndexEntry& right) noexcept;
// id, 경로 순이다.
int CompareIndexIdPath(const AssetIndexEntry& left, const AssetIndexEntry& right) noexcept;
// 소유자, 경로 순이다(참조 기록끼리).
int CompareIndexOwnerPath(const AssetIndexEntry& left, const AssetIndexEntry& right) noexcept;

// 다른 에셋이 소유한다고 적은 항목인지다(FindByOwner의 대상).
bool HasOtherOwner(const AssetIndexEntry& entry) noexcept;

// key가 폴더 base("game/maps") 아래의 비교 키인지다. base 자신과 "game/maps2"는 아니다.
bool IsKeyUnder(StringView key, StringView base) noexcept;

// 경로 순 테이블에서 base 아래 항목이 이어진 구간이다.
Span<AssetIndexEntry* const> EntriesUnder(Span<AssetIndexEntry* const> byPath,
                                          StringView base) noexcept;
// 경로 순 테이블에서 비교 키가 key인 구간이다.
Span<AssetIndexEntry* const> EntriesWithKey(Span<AssetIndexEntry* const> byPath,
                                            StringView key) noexcept;
// id 순 테이블에서 id가 같은 구간이다.
Span<AssetIndexEntry* const> EntriesWithId(Span<AssetIndexEntry* const> byId, AssetId id) noexcept;

} // namespace rocks::asset_index_detail
