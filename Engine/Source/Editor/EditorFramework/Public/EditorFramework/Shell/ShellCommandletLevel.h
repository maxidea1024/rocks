#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

struct ShellCommandletContext;

// path(논리 경로 — "/Game/Maps/Alps")의 레벨을 context.levels에
// 연다(Docs/Design/RocksStrata 53.3절). 연 뒤 편집 World의 프레임 갱신과 World 서비스의 프레임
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

} // namespace rocks::editor
