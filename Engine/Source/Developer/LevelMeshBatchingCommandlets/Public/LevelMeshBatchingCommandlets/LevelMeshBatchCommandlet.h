#pragma once

#include <Core/Commandlet/Commandlet.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::commandlet_host {

inline constexpr StringView LevelMeshBatchName = "level-mesh-batch";

// level-mesh-batch --level=<레벨> --prefab=<prefab> [--check|--force] [--project=<dir>]
// [--wait=<초>]
// level-mesh-batch --update-of=<레벨이나 prefab> [--check|--force] [--project=<dir>]
// [--wait=<초>]
//
// 레벨에 놓인 정적 메시를 같은 것끼리 묶어 prefab에 저장한다(SaveLevelMeshBatch —
// Docs/Design/Prefab/35-Pf9cMeshBatch.ko.md 16.43.8절). prefab이 없는 경로면 새로 만든다.
// --update-of는 그 에셋이 바뀌면 달라질 수 있는 묶음을 모두 다시 묶는다. 하나가 실패해도 나머지를
// 계속한다. --check는 아무것도 쓰지 않고 저장된 묶음이 원본과 맞는지만 본다. --force는 같아도 다시
// 쓴다(묶은 prefab을 손으로 고친 것은 알아보지 못한다).
//
// context는 AssetCommandContext다. typeHooks가 제품 hook을 걸어야 원본 레벨이 색인에 남는다
// (--update-of가 그것으로 찾는다).
//
// 종료 코드: 저장했거나 이미 같으면 0, 실패했거나 --check에서 하나라도 다르면 1, 사용법 오류 2.
// 오류: 메모리 부족, 출력 실패.
ROCKS_LEVELMESHBATCHINGCOMMANDLETS_API Result<int32>
RunLevelMeshBatchCommand(void* context, Span<const StringView> args,
                         CommandletOutput& output) noexcept;

} // namespace rocks::commandlet_host
