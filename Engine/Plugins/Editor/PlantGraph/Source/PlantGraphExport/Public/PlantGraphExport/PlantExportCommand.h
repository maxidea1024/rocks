#pragma once

#include <Core/Commandlet/Commandlet.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::commandlet_host {

inline constexpr StringView PlantExportName = "plant-export";

// plant-export <그래프|폴더>... [--force] [--check] [--project=<dir>] [--wait=<초>]
//
// 식물 그래프의 Export 노드마다 메시 에셋을 만든다(ExportPlantGraphs, Docs/Design/Foliage 19.7절).
// 폴더를 주면 그 아래의 그래프를 모두 내보낸다. 하나가 실패해도 나머지를 계속한다. 내용이
// 마지막으로 내보낸 것과 같으면 쓰지 않으며, --force는 늘 쓴다. --check는 만들 것만 찍는다.
//
//   plant-export --project=D:/Games/Forest /Game/Trees
//
// context는 AssetCommandContext다. 그 allocator는 여러 스레드가 함께 써도 되는 것이어야 한다.
//
// 종료 코드: 실패한 노드가 없으면 0, 있으면 1, 사용법 오류 2. 오류: 메모리 부족, 출력 실패.
ROCKS_PLANTGRAPHEXPORT_API Result<int32> RunPlantExportCommand(void* context,
                                                               Span<const StringView> args,
                                                               CommandletOutput& output) noexcept;

} // namespace rocks::commandlet_host
