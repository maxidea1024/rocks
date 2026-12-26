#pragma once

#include <AssetCommandlets/AssetCommandletSupport.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <ScriptLevelHooks/ScriptCookPrograms.h>
#include <ScriptLevelHooks/ScriptCookScripts.h>

#include "CommandletCookProcessors.h"

// 명령 실행 파일의 asset-cook Sparks 준비다(Docs/Design/ScriptRuntime/38-EI6f3b.ko.md 32.129절
// b2-D10, Docs/Design/SparksRelease.ko.md 4절): `--sparks-program`이 있으면 목록들을 묶음으로
// 만들고(ScriptCookPrograms), 쿠킹 세션의 TypeRegistry·hook 표로 ScriptCookScripts를 세우고 레벨
// 처리기에 클래스 키 공급을 건다. 명령 끝에 공급을 떼고 소멸한다.
//
// 사용 예(CommandletHost):
//   CommandletCookScripts cookScripts(allocator, cookProcessors);
//   assetContext.cookScripts = {&BeginCommandletCookScripts, &EndCommandletCookScripts,
//                               &cookScripts};
namespace rocks {

// 한 명령이 받는 프로그램 수다(뺀 코드의 구분마다 하나).
inline constexpr usize MaxCommandletCookPrograms = 3;

// 명령 동안 산다. cook(처리기 묶음)은 이 객체보다 오래 산다.
struct CommandletCookScripts {
    CommandletCookScripts(Allocator& allocator, CommandletCookProcessors& cook) noexcept
        : allocator(allocator), cook(cook), programs(allocator) {
    }

    Allocator& allocator;
    CommandletCookProcessors& cook;
    ScriptCookPrograms programs;
    // programs를 가리키는 쿠커 입력이다(뺀 코드의 구분은 셋이다).
    CookScriptProgramFile files[MaxCommandletCookPrograms];
    UniquePtr<ScriptCookScripts> scripts;
};

// state(CommandletCookScripts*)에 ScriptCookScripts를 세운다(엔진·프로젝트 Config는 session
// layout). 오류: null state InvalidArgument, 두 번째 begin WrongContext, 목록을 읽지 못함·구분이나
// 소스가 맞지 않음(ScriptCookPrograms::Load — reason에 까닭), 없는 에셋을 가리키는 리터럴
// (ScriptCookScripts::AddPrograms — reason에 까닭), Start의 오류(할당·hook 등록), 할당 실패.
// 실패면 아무것도 남기지 않는다.
Result<void> BeginCommandletCookScripts(void* state, commandlet_host::EditSession& session,
                                        Span<const StringView> programFiles,
                                        config::ConfigContext* settings,
                                        commandlet_host::AssetCookScriptOutput& cooked,
                                        StringBuilderBase& reason) noexcept;

// 레벨 처리기의 키 공급을 떼고 ScriptCookScripts를 없앤다(R1 소멸 순서는 그 소멸자).
void EndCommandletCookScripts(void* state) noexcept;

} // namespace rocks
