#pragma once

#include <Base/Guid.h>
#include <Core/Result.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/AssetId.h>

// 스크립트 그래프 컴파일이 부르는 스크립트(모듈·함수·동적 입력)의 그래프 문서를 찾는
// interface다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.7절). 편집기·쿠킹은 자산
// 데이터베이스로, 시험은 문서 표로 구현한다.
//
// 사용 예:
//   class Scripts final : public PlumeScriptResolver {
//   public:
//       Result<const nodegraph::GraphDocument*>
//       ResolveScript(AssetId script, Guid version) const noexcept override { ... }
//   };
//   request.scripts = &scripts;
namespace rocks {

class PlumeScriptResolver {
public:
    virtual ~PlumeScriptResolver() noexcept = default;

    // script 자산의 version 그래프 문서를 돌려준다(빈 version은 노출 버전 — 버전 해석은 구현
    // 몫이다). 문서는 정규 순서(CanonicalizeGraphDocument 뒤)이고 요청 등록표의 이름 pool을 쓰며
    // CompilePlumeScript 호출 동안 살아 있고 바뀌지 않는다.
    // 오류: 찾지 못하면 NotFound(컴파일은 ScriptNotFound 메시지), 할당 실패는 OutOfMemory(컴파일
    // 함수 실패). 그 밖의 오류도 ScriptNotFound 메시지가 된다(원인 로그는 구현이 남긴다).
    virtual Result<const nodegraph::GraphDocument*> ResolveScript(AssetId script,
                                                                  Guid version) const noexcept = 0;
};

} // namespace rocks
