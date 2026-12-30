#pragma once

#include <AssetRuntime/AssetTypeHooks.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <LevelAssetsEditor/LevelNodeTagSink.h>
#include <Prefab/PrefabOverride.h>

namespace rocks::prefab_editor_detail {

// set의 값, key의 값, 추가 노드의 기록에서 색인 태그를 모은다(Docs/Design/Prefab 16.44절). 중첩
// 인스턴스처럼 기록이 빈 추가 노드는 건너뛴다. 오류는 CollectLevelRecordTags의 것이다.
Result<void> CollectPrefabOverrideRecordTags(Allocator& allocator, const AssetTypeHookTable& table,
                                             const PrefabOverrideSet& set,
                                             LevelNodeTagSink& sink) noexcept;

} // namespace rocks::prefab_editor_detail
