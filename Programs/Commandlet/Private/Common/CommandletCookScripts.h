#pragma once

#include <AssetCommandlets/AssetCommandletSupport.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <ScriptLevelHooks/ScriptCookScripts.h>

#include "CommandletCookProcessors.h"

// 명령 실행 파일의 asset-cook Sparks 준비다(Docs/Design/ScriptRuntime/38-EI6f3b.ko.md 32.129절
// b2-D10): `--sparks-program`이 있으면 쿠킹 세션의 TypeRegistry·hook 표로 ScriptCookScripts를
// 세우고 레벨 처리기에 클래스 키 공급을 건다. 명령 끝에 공급을 떼고 소멸한다.
//
// 사용 예(CommandletHost):
//   CommandletCookScripts cookScripts(allocator, cookProcessors);
//   assetContext.cookScripts = {&BeginCommandletCookScripts, &EndCommandletCookScripts,
//                               &cookScripts};
namespace rocks {

// 명령 동안 산다. cook(처리기 묶음)은 이 객체보다 오래 산다.
struct CommandletCookScripts {
    CommandletCookScripts(Allocator& allocator, CommandletCookProcessors& cook) noexcept
        : allocator(allocator), cook(cook) {
    }

    Allocator& allocator;
    CommandletCookProcessors& cook;
    UniquePtr<ScriptCookScripts> scripts;
};

// state(CommandletCookScripts*)에 ScriptCookScripts를 세운다(엔진·프로젝트 Config는 session
// layout). 오류: null state InvalidArgument, 두 번째 begin WrongContext, Start의 오류(할당·hook
// 등록), 할당 실패. 실패면 아무것도 남기지 않는다.
Result<void> BeginCommandletCookScripts(void* state, commandlet_host::EditSession& session,
                                        StringView programFile,
                                        config::ConfigContext* settings) noexcept;

// 레벨 처리기의 키 공급을 떼고 ScriptCookScripts를 없앤다(R1 소멸 순서는 그 소멸자).
void EndCommandletCookScripts(void* state) noexcept;

} // namespace rocks
