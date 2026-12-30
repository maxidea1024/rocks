#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

struct ShellCommandletContext;

// path(논리 경로 — "/Game/Maps/Alps")의 레벨을 context.levels에
// 연다(Docs/Design/RocksStrata 55.3절). 연 뒤 편집 World의 프레임 갱신과 World 서비스의 프레임
// 처리를 한 번 한다. 그래서 바로 고치고 저장할 수 있다. 옮긴 레벨은 별칭으로 찾는다.
//
// 결과가 거짓이면 열지 못했다. 까닭은 "<command>: "로 시작하는 한 줄로 표준 오류에 썼다. 오류: 출력
// 실패, 할당 실패.
//
// 사용 예:
//   auto opened = OpenCommandletLevel(context, "terrain-import", "/Game/Maps/Alps");
//   if (!opened) { return Result<int32>::Failure(opened.Error()); }
//   if (!opened.Value()) { return Result<int32>::Success(1); }
ROCKS_EDITORFRAMEWORK_API Result<bool>
OpenCommandletLevel(ShellCommandletContext& context, StringView command, StringView path) noexcept;

// 연 레벨을 저장한다. 편집 뒤에 미룬 World의 일을 한 번 처리한 뒤 저장한다. path는 까닭을 쓸 때의
// 이름이다(OpenCommandletLevel에 준 것). 결과가 거짓이면 저장하지 못했고, 까닭은 위와 같이 썼다.
// 오류도 위와 같다.
//
// 사용 예:
//   auto saved = SaveCommandletLevel(context, "terrain-import", path);
ROCKS_EDITORFRAMEWORK_API Result<bool>
SaveCommandletLevel(ShellCommandletContext& context, StringView command, StringView path) noexcept;

} // namespace rocks::editor
