#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

// 쿠커가 에셋과 함께 게시할 Sparks 프로그램의 입력이다(Docs/Design/SparksRelease.ko.md 4절).
// 내용은 만드는 쪽(asset-cook의 Sparks 준비 — ScriptCookScripts)이 검사한다. 쿠커는 byte의 형식을
// 보지 않는다.
namespace rocks {

// 프로그램 묶음(`.sparkpack`) 하나다. 두 칸 모두 빌림이다 — CookProject가 돌아올 때까지 살아
// 있어야 한다.
//
// 사용 예:
//   const CookScriptProgramFile programs[] = {{CookedScriptProgramNoServer, client.View()},
//                                             {CookedScriptProgramNoClient, server.View()}};
//   request.scriptPrograms = programs;
struct CookScriptProgramFile {
    // 뺀 코드의 구분이다(CookedScriptProgramAll·NoServer·NoClient). 한 쿠킹에 같은 구분을 두 번 줄
    // 수 없다.
    StringView formatId;
    // 파일 내용이다(비면 안 된다).
    Span<const uint8> bytes;
};

} // namespace rocks
