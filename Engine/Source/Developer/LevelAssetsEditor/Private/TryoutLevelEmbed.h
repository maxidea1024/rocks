#pragma once

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <LevelAssets/LevelInstanceRow.h>
#include <LevelAssetsEditor/TryoutLevelCopy.h>
#include <World/World.h>

// Tryout으로 뜬 스트리밍 레벨에 Embedded 레벨 인스턴스의 안쪽 레벨을 굽는다(Docs/Design/
// WorldStreaming 3.8절 11).
namespace rocks::level_detail {

// EncodeLevelForTryout이 뜬 body를 안쪽 레벨까지 든 편집 구성 본문으로 바꾼다. 쿠킹과 같은
// 합치기(EmbedLevelInstances)라 셀을 나눈 결과가 쿠킹과 같다. body.streaming.descriptors는 바깥
// 레벨의 행이고, 합친 행으로 바뀐다. 합친 인스턴스의 Guid는 body.streaming.embeddedInstances에
// 둔다. instances는 바깥 레벨의 굽는 인스턴스 행(entity 순)이며 비면
// 본문을 그대로 둔다. standalone은 따로 읽는 인스턴스 행이고, 그 행의 상자를 안쪽 레벨의 크기로
// 바꾼다(3.10절). 안쪽 레벨은 packages의 레벨 에셋에서 읽는다.
//
// 안쪽 레벨의 componentData 행은 Tryout 용도 native 블록이 되어 body.nativeNodes·nativeData에
// 더해지고, 뺀 인스턴스 Actor의 native 노드는 사라진다. 읽지 못한 행과 대상이 없는 행은 Error
// 로그만 남긴다. packages에 새로 연 패키지는 부른 쪽이 닫는다.
//
// 오류(Error 로그): 합치기 오류(EmbedLevelInstances), 본문 해석·인코딩 오류, 할당 실패. 실패하면
// 본문과 native 데이터는 그대로고 body.streaming.descriptors는 정하지 않는다.
Result<void> EmbedTryoutLevels(Allocator& allocator, World& edit, EditorPackageSet& packages,
                               const AssetTypeHookTable& hooks,
                               Span<const LevelInstanceRow> instances,
                               Span<const LevelInstanceRow> standalone,
                               TryoutLevelBody& body) noexcept;

} // namespace rocks::level_detail
