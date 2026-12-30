#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <LevelAssets/LevelInstanceRow.h>
#include <LevelAssets/StreamingActorDescriptor.h>
#include <LevelAssets/WorldLayerType.h>
#include <World/Streaming/WorldStreamingSettings.h>
#include <World/World.h>

// 저장하는 navmesh에 드는 월드 층의 판정이다(Docs/Design/Navigation 8.8절). 셀의 baseNavigation과
// 내보내기가 뺄 Actor를 같은 함수로 정해 둘이 어긋나지 않는다.
namespace rocks::level_detail {

// settings.layers와 같은 순서로, 그 층이 baseNavigationLayers에 있는지를 out에 둔다. 편집 자료
// 없이 지은 프로그램에서는 모두 거짓이다. 오류: 할당 실패.
Result<void> ListBaseNavigationLayers(const WorldStreamingSettings& settings,
                                      Array<bool>& out) noexcept;

// 층 번호 cellLayers를 가진 셀이 저장하는 navmesh에 드는지다. 층이 없거나 하나라도 baseLayers가
// 참이면 든다.
bool IsBaseNavigationCell(Span<const uint16> cellLayers, Span<const bool> baseLayers) noexcept;

// level의 Actor 가운데 저장하는 navmesh에서 뺄 것을 out에 둔다(순서는 정하지 않는다). rows를 셀
// 나누기와 같은 함수로 묶어, 저장하는 navmesh에 들지 않는 셀의 행을 Actor로 바꾼다. 배치 행은 그
// 배치가 펼친 Actor 모두다. World에 없는 행은 넘어간다(Tryout은 구운 안쪽 레벨의 행도 가진다).
// layerTypes는 맵 층과 같은 순서의 종류다. 스트리밍을 끈 레벨과 층이 있는 행이 없는 레벨은 빈
// 목록이다.
//
// embedded는 rows에 아직 들어 있는 굽는 레벨 인스턴스의 행이다(entity 순). 쿠킹은 그 행과 그것을
// 가리키는 참조를 빼고 묶으므로 여기서도 뺀다. 이미 구운 rows면 비운다.
//
// 오류: BuildStreamingPartition의 오류, 이름 pool 없음 NotReady, 객체 접근 오류, 할당 실패.
Result<void> FindLayeredNavigationActors(Allocator& allocator, World& world, ObjectHandle level,
                                         Span<const WorldLayerType> layerTypes,
                                         Span<const StreamingActorDescriptor> rows,
                                         Span<const LevelInstanceRow> embedded,
                                         Array<ObjectHandle>& out) noexcept;

// rows 가운데 층이 있는 행이 있는지다. 없으면 층 에셋을 읽을 필요가 없다.
bool HasLayeredRows(Span<const StreamingActorDescriptor> rows) noexcept;

} // namespace rocks::level_detail
