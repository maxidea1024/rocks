#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Result.h>
#include <LevelAssets/WorldLayerType.h>
#include <Object/AssetId.h>
#include <World/World.h>

// 편집 쪽에서 맵의 월드 층을 읽는다(Docs/Design/WorldStreaming 2.3절). 레벨 저장의 navigation
// 데이터와 Tryout이 함께 쓴다.
namespace rocks {

class EditorPackageSet;

namespace level_detail {

// 층 에셋 하나에서 읽은 값이다.
struct WorldLayerFacts {
    // 에셋이 없으면 Editor다. 셀 나누기가 그 층을 뺀다.
    WorldLayerType type = WorldLayerType::Editor;
    // 디버그 그리기가 쓰는 색이다(WorldLayerAsset::debugColor).
    Color debugColor;
    // 색인에 그 에셋이 있는지다.
    bool exists = false;
};

// level의 WorldSettings가 가진 층 에셋 id를 순서대로 out 뒤에 더한다. 오류: 객체 접근 오류, 할당
// 실패.
Result<void> ListMapWorldLayers(World& world, ObjectHandle level, Array<AssetId>& out) noexcept;

// 층 에셋 id를 읽는다. 열려 있지 않으면 연다. 연 패키지를 닫는 것은 부르는 쪽 몫이다
// (EditorPackageSet::CloseTemporary). 색인에 없는 층은 exists가 거짓인 값이고 오류가 아니다. 오류:
// 색인 조회·열기·객체 접근 오류, 편집 자료 없이 지은 프로그램은 Unsupported.
Result<WorldLayerFacts> ReadWorldLayer(EditorPackageSet& packages, AssetId id) noexcept;

} // namespace level_detail

} // namespace rocks
