#pragma once

#include "TerrainCommandOption.h"
#include "TerrainCommandUsage.h"

#include <Core/Containers/Span.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {

// args를 options에 읽는다. 값은 args의 문자열을 빌린다. 모르는 인자, 두 번 준 인자, 빈 값, 빠진
// 필수 옵션이면 그 까닭을 돌려준다. 옵션의 이름은 대소문자를 가린다. 오류: 할당 실패 OutOfMemory.
//
// 사용 예:
//   StringView level;
//   bool isMerged = false;
//   TerrainCommandOption options[] = {
//       {.name = "--level", .value = &level, .isRequired = true},
//       {.name = "--merged", .flag = &isMerged}};
//   const auto wrong = ReadTerrainCommandOptions(args, options);
//   if (wrong && wrong.Value()) { ... wrong.Value()->reason ... }
Result<Optional<TerrainCommandUsage>>
ReadTerrainCommandOptions(Span<const StringView> args, Span<TerrainCommandOption> options) noexcept;

} // namespace rocks
