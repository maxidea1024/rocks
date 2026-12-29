#pragma once

#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <SparksTools/LevelScriptEdit.h>

namespace rocks::editor {

// 편집할 레벨 스크립트 파일이다.
struct LevelScriptEditFile {
    // `.spark` 파일의 절대 경로다(구분자는 '/'나 '\').
    StringView path;
    // 프로젝트 폴더의 절대 경로다. 요청을 받은 VS Code 창에 파일이 없으면 확장이 이 폴더의 창으로
    // 넘긴다. 비면 넘기지 않는다.
    StringView folder;
};

// VS Code의 Sparks 확장에 편집을 맡기는 URI를 짓는다(Docs/Design/LevelScript 4.8절 "언어 서버
// 채널"). 확장이 언어 서버에 물어 편집하고 저장한다. 답은 돌아오지 않으므로 부르는 쪽은 컴파일된
// 클래스에서 필드를 찾는다. request.event가 비면 참조 추가, 아니면 이벤트 추가다. 오류: 필요한 값이
// 빔, 절대 경로가 아닌 file, field와 reference의 이름이 다름, 잘못된 UTF-8은 InvalidArgument, 할당
// 실패 OutOfMemory(out은 그대로다).
//
// 사용 예:
//   sparks::tools::LevelScriptEditRequest request;
//   request.className = "Stage01";
//   request.reference = {.name = "Gate", .type = "Actor", .module = {}};
//   (void)MakeLevelScriptEditUri({"C:/Game/Scripts/Levels/Stage01.spark", "C:/Game"}, request,
//                                uri);
Result<void> MakeLevelScriptEditUri(const LevelScriptEditFile& file,
                                    const sparks::tools::LevelScriptEditRequest& request,
                                    String& out) noexcept;

} // namespace rocks::editor
