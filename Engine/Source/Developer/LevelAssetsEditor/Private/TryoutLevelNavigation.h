#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <LevelAssetsEditor/TryoutLevelStreaming.h>
#include <Object/AssetId.h>
#include <World/World.h>

namespace rocks {

class EditorPackageSet;

namespace level_detail {

// 레벨 에셋 asset이 저장한 navigation 데이터를 풀어 out에 읽는다. 저장한 것이 없거나 패키지가 열려
// 있지 않으면 out을 건드리지 않고 성공한다. 편집 World로 여는 길(Docs/Design/Navigation 15.4절)과
// 스트리밍 Tryout이 쓴다. 값은 데이터가 레벨보다 낡은 것으로 적혀 있는지다(15.6절). 오류: 패키지
// 읽기·압축 풀기 실패(CorruptData 등), 할당 실패.
Result<bool> ReadStoredLevelNavigation(EditorPackageSet& packages, AssetId asset,
                                       Array<uint8>& out) noexcept;

// 스트리밍 Tryout이 셀에 나눌 navigation 데이터를 out에 읽는다(Docs/Design/Navigation 8.2절
// ND70). 편집 World의 navmesh를 내보내고, 이 세션에서 짓지 않았으면 레벨 에셋 asset이 저장한
// 데이터를 쓴다. streaming의 행과 층(먼저 채운다)으로 정한 Actor는 저장과 같이 뺀다(8.8절). 둘 다
// 없으면 out은 빈다. 읽지 못하면 Warning을 남기고 out을 비운 채 성공한다(navmesh 때문에 Tryout을
// 막지 않는다). 오류: 할당 실패.
Result<void> ReadTryoutNavigation(Allocator& allocator, World& edit, ObjectHandle level,
                                  EditorPackageSet& packages, AssetId asset,
                                  const TryoutLevelStreaming& streaming,
                                  Array<uint8>& out) noexcept;

} // namespace level_detail

} // namespace rocks
