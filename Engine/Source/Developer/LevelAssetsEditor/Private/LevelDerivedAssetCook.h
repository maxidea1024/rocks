#pragma once

#include <AssetCooker/CookProcessor.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <LevelAssets/StreamingCellRecord.h>
#include <Object/AssetId.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRegistry.h>

#include "LevelEmbedCook.h"

// 레벨이 저장 태그로 선언한 파생 에셋을 주 레벨과 셀에 나눠 싣는다(Docs/Design/AssetSystem 24.5절,
// Docs/Design/WorldStreaming 3.6절 규칙 1). 셀 본문의 노드만 쓰는 것은 그 셀과 함께 읽고 함께
// 내린다. 예: 지형 region의 조합 머티리얼.
namespace rocks::level_detail {

// 본문마다 노드가 선언한 파생 에셋이다. 스트리밍 레벨 하나의 쿠킹 동안 산다.
struct LevelBodyDerivedAssets {
    LevelBodyDerivedAssets(Allocator& allocator, CookContext& cookContext) noexcept
        : context(&cookContext), bodies(allocator) {
    }

    CookContext* context = nullptr;
    // 0번은 주 본문이고 그 뒤는 셀 번호 순이다. 본문마다 id 순이고 중복이 없다.
    Array<Array<AssetId>> bodies;
};

// LevelRecodeCells::visitNodes다(user = LevelBodyDerivedAssets*). 본문 하나에 실린 nodes에서 레벨
// 저장과 같은 태그 hook(LevelNodeTagsHook)으로 파생 에셋을 다시 모아 bodies 끝에 더한다.
//
// 오류: 태그 hook의 오류(Error 로그), 할당 실패.
Result<void> CollectBodyDerivedAssets(ObjectRegistry& registry, const ObjectAccessContext& access,
                                      Span<const ObjectHandle> nodes, void* user) noexcept;

// 레벨과 embedded(구운 안쪽 레벨)가 저장 태그로 선언한 파생 에셋을 id 순으로 나눠 싣는다. 셀 본문이
// 선언한 것은 그 셀의 assets에(Soft), 주 본문이 선언했거나 어느 본문도 선언하지 않은 것은
// references에(Hard) 더한다. found.bodies가 비면(나누지 않는 레벨) 모두 references에 둔다. cells는
// 셀 번호 순이다.
//
// 본문이 저장 태그에 없는 것을 선언하면 쿠킹 대상이 아니므로 싣지 않고 StaleIndexTags 경고와
// Warning 로그를 남긴다. 그 노드가 있는 레벨(이 레벨이나 로그에 적은 안쪽 레벨)을 다시 저장하면
// 사라진다.
//
// hlod는 embedded 가운데 HLOD 레벨이다(없으면 null). 이 쿠킹이 뺀 HLOD Actor만 쓰던 것은 어느
// 본문에도 없으므로, hlod만 선언한 것은 본문에 있을 때만 싣는다.
//
// 오류(진단은 context): 파생 에셋을 열지 못함, 대표 에셋 없음 MissingDependency, 할당 실패.
Result<void> PlaceLevelDerivedAssets(const LevelBodyDerivedAssets& found,
                                     Span<const UniquePtr<LevelEmbedSource>> embedded,
                                     const LevelEmbedSource* hlod, Array<ObjectHandle>& references,
                                     Array<StreamingCellRecord>& cells) noexcept;

} // namespace rocks::level_detail
