#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/StringBuilder.h>
#include <SparksCompiler/Compilation.h>
#include <SparksTools/LevelScriptEdit.h>

// 레벨 스크립트 편집의 계산이다(Docs/Design/SparksLevelScriptCommands.ko.md 3절). 디스크 편집
// (EditLevelScript)과 언어 서버가 컴파일하는 방법만 달리해 함께 쓴다.
namespace rocks::sparks::tools::detail {

// 원문 하나를 컴파일한 결과다. 모듈을 찾지 못했으면 module이 NoModule이다.
struct LevelScriptCompiled {
    const Compilation* compilation = nullptr;
    const SourceSet* sources = nullptr;
    const DiagnosticList* diagnostics = nullptr;
    uint32 module = NoModule;
};

// 레벨 스크립트 파일의 내용을 바꿔 가며 컴파일한다.
class LevelScriptCompiler {
public:
    virtual ~LevelScriptCompiler() = default;

    // 파일 내용을 text로 보고 Rules 단계까지 컴파일한다. 결과는 다음 Compile까지 유효하다. 값
    // false는 작업 공간을 읽지 못함이고 까닭이 problem에 있다. 실패: 할당 실패.
    virtual Result<bool> Compile(StringView text, LevelScriptCompiled& out,
                                 StringBuilderBase& problem) noexcept = 0;
};

// text에 request의 편집을 계산해 out에 둔다. 넣을 것마다 다시 컴파일해, 편집 전에 없던 진단이
// 생기면 거부한다. 값 false와 실패는 EditLevelScript와 같다.
Result<bool> PlanLevelScriptEdit(Allocator& allocator, LevelScriptCompiler& compiler,
                                 StringView text, const LevelScriptEditRequest& request,
                                 LevelScriptEdit& out) noexcept;

} // namespace rocks::sparks::tools::detail
