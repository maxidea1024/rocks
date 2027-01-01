#pragma once

#include <AssetDatabase/AssetIndex.h>

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

// 레벨의 HLOD 자료와 HLOD 레벨을 색인만 보고 찾는다(Docs/Design/Hlod 5.5절).
namespace rocks::level_detail {

// entry의 태그 key 가운데 값이 asset인 것이 있는지다. 해석하지 못한 값은 없는 것으로 본다.
bool TagPointsAt(const AssetIndexEntry& entry, StringView key, AssetId asset) noexcept;

// entry의 쿠킹이 HLOD 자료 data를 읽는지다: 스트리밍 레벨이고, data가 태그 LevelHlodDataTagKey의
// 값이면서 이 레벨의 자료다(LevelHlodDataId).
bool ReadsHlodData(const AssetIndexEntry& entry, AssetId data) noexcept;

// 레벨 하나의 굽기 결과다. 색인에 없거나 가리키지 않으면 null이다.
struct LevelHlodEntries {
    const AssetIndexEntry* data = nullptr;
    const AssetIndexEntry* level = nullptr;
};

// entry의 쿠킹이 읽는 굽기 결과를 찾는다. 같은 id가 둘인 에셋은 없는 것으로 본다(쿠킹이 따로
// 진단한다). 오류: 그 밖의 색인 조회 오류.
Result<LevelHlodEntries> FindLevelHlod(const AssetIndexEntry& entry,
                                       const AssetIndex& index) noexcept;

} // namespace rocks::level_detail
