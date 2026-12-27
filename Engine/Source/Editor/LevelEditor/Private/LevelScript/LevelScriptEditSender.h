#pragma once

#include "LevelScriptRequests.h"

#include <Core/Result.h>
#include <Platform/File.h>
#include <SparksTools/LevelScriptEdit.h>

namespace rocks::editor {

class SourceCodeAccess;

// 계산한 편집을 사용자의 원천 편집기로 보낸다(Docs/Design/LevelScript 11.10절 LS4d3).
// - Visual Studio Code: 확장에 request를 맡긴다. 저장하지 않은 내용까지 아는 언어 서버가 다시
//   계산하므로 edit의 원문은 쓰지 않는다. 이 함수가 돌아올 때 파일은 아직 그대로다.
// - 다른 편집기: edit.text를 파일에 원자 교체로 쓰고 edit.cursor의 줄을 연다. 넣을 것이 없으면
//   쓰지 않고 열기만 한다.
// edit는 디스크의 file.path에 request를 계산한 EditLevelScript의 결과다. 편집기를 열지 못한 까닭은
// access가 알림으로 알린다. 값 false는 그래서 편집을 보내지 못했음이다(Visual Studio Code). 다른
// 편집기는 파일을 이미 썼으므로 열지 못해도 true다. 오류: URI를 짓지 못함, 쓰기의 원인, 할당 실패.
//
// 사용 예:
//   auto planned = sparks::tools::EditLevelScript(allocator, files, paths, schemas, file.path,
//                                                 request, edit);
//   if (planned && planned.Value()) {
//       auto sent = SendLevelScriptEdit(access, files, file, request, edit);
//   }
Result<bool> SendLevelScriptEdit(SourceCodeAccess& access, platform::FileSystem& files,
                                 const LevelScriptEditFile& file,
                                 const sparks::tools::LevelScriptEditRequest& request,
                                 const sparks::tools::LevelScriptEdit& edit) noexcept;

// text의 byte 위치 at이 있는 줄과 열이다(1부터 — SourceCodeAccess::OpenFileAtLine). 열은 글자
// (code point) 수로 센다. at은 text의 byte 수 이하다.
struct LevelScriptPosition {
    uint32 line = 1;
    uint32 column = 1;
};

LevelScriptPosition FindLevelScriptPosition(StringView text, uint32 at) noexcept;

} // namespace rocks::editor
