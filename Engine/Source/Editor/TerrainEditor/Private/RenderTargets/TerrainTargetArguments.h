#pragma once

#include "../Commandlets/TerrainCommandUsage.h"
#include "TerrainTargetOperation.h"

#include <Core/Containers/Array.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks {

struct TerrainTargetRequest;

// 콘솔에 적은 줄을 인자로 나눈다(Docs/Design/Terrain 17.6절). 공백과 탭에서 나누고, 큰따옴표 안의
// 공백은 그대로 둔다. 따옴표는 뺀다: `--terrain="Big Terrain"`은 `--terrain=Big Terrain` 하나다.
// 닫지 않은 따옴표면 그 까닭을 돌려준다. 오류: 할당 실패.
Result<Optional<TerrainCommandUsage>> SplitTerrainTargetLine(StringView line,
                                                             Array<String>& arguments) noexcept;

// arguments를 operation의 요청으로 읽는다. "--"로 시작하지 않는 하나가 render target의 경로다.
// 틀렸으면 그 까닭을 돌려주고, 까닭의 글은 arguments를 빌린다. 오류: 할당 실패.
//
// 사용 예:
//   Array<String> arguments(allocator);
//   auto wrong = SplitTerrainTargetLine(line, arguments);
//   TerrainTargetRequest request;
//   if (wrong && !wrong.Value()) { wrong = ReadTerrainTargetRequest(op, arguments, request); }
Result<Optional<TerrainCommandUsage>>
ReadTerrainTargetRequest(TerrainTargetOperation operation, const Array<String>& arguments,
                         TerrainTargetRequest& request) noexcept;

} // namespace rocks
