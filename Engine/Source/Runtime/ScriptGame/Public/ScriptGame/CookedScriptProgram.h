#pragma once

#include <Base/Types.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Platform/File.h>
#include <ScriptGame/ScriptProgram.h>
#include <SparksVm/CodeStrip.h>

// 게임이 Sparks 프로그램을 어디서 읽을지 정하고, 쿠킹한 묶음을 읽는다(Docs/Design/
// SparksRelease.ko.md 5절 SR-D4·SR-D5). ScriptGameSubsystem이 쓴다. 구성과 타깃은 인자라서 규칙
// 전체를 한 실행 파일로 시험한다.
namespace rocks {

struct CookedManifest;
struct CookedManifestArtifact;

// 뺀 코드의 매니페스트 구분 이름(CookedScriptProgramAll·NoServer·NoClient)이다.
ROCKS_SCRIPTGAME_API StringView CookedScriptProgramFormat(sparks::CodeStrip strip) noexcept;

// 그 묶음의 이름(`Project-<구분>`)을 out 뒤에 붙인다. 진단과 ScriptProgram::ModuleFile에 쓴다.
ROCKS_SCRIPTGAME_API void AppendCookedScriptProgramName(StringBuilderBase& out,
                                                        sparks::CodeStrip strip) noexcept;

struct ScriptProgramQuery {
    // 목록 경로다. 설정(`script.program_file`)이 있으면 그 값이고 configured가 참이다. 없으면 기본
    // 경로이고, 기본 경로를 모르면(실행 파일 경로를 붙잡지 않은 process) 비어 있다.
    StringView list;
    bool configured = false;
    bool release = false;                     // 출시 구성이다: 목록을 읽지 않는다
    bool runsServer = false;                  // 이 실행 파일에 서버 전용 코드가 있다
    bool runsClient = false;                  // 이 실행 파일에 클라이언트 전용 코드가 있다
    const CookedManifest* manifest = nullptr; // 연 쿠킹 매니페스트다(없으면 null)
};

enum class ScriptProgramPlace : uint8 {
    List, // 목록 파일(ScriptProgram::Load). 기본 경로에 없으면 스크립트 없는 게임이다
    Pack, // 쿠킹한 묶음(ReadCookedScriptProgram)
    None  // 스크립트 없는 게임이다(출시 구성)
};

struct ScriptProgramChoice {
    ScriptProgramPlace place = ScriptProgramPlace::None;
    // Pack일 때 매니페스트의 행(매니페스트를 빌린다)과 그 뺀 코드다.
    const CookedManifestArtifact* pack = nullptr;
    sparks::CodeStrip strip = sparks::CodeStrip::None;
};

// 읽을 곳을 정한다. 개발 구성은 설정한 목록, 기본 경로에 있는 목록, 묶음 순이고, 출시 구성은
// 묶음뿐이다. 묶음은 이 실행 파일이 돌리지 않는 코드를 뺀 것을 먼저 고르고, 없으면 빼지 않은 것을
// 고른다. 실패(reason에 영어 한 줄):
//   - 출시 구성에 목록을 설정했거나, 필요한 기본 경로를 모르면 InvalidArgument.
//   - 묶음은 있는데 이 실행 파일이 돌릴 수 있는 것이 없으면 Unsupported.
//   - 출시 구성에 묶음은 없고 기본 경로에 목록이 있으면 NotFound(목록 없이 쿠킹한 것이다).
//   - 목록이 있는지 볼 수 없으면 파일 오류.
//
// 사용 예:
//   auto choice = ChooseScriptProgram(files, query, reason);
//   if (choice && choice.Value().place == ScriptProgramPlace::Pack) {
//       auto program = ReadCookedScriptProgram(files, cookedRoot, choice.Value(), reason);
//   }
ROCKS_SCRIPTGAME_API Result<ScriptProgramChoice>
ChooseScriptProgram(platform::FileSystem& files, const ScriptProgramQuery& query,
                    StringBuilderBase& reason) noexcept;

// 고른 묶음을 읽는다. choice는 place가 Pack인 결과다. 파일 크기와 해시를 매니페스트와 대조한 바로
// 그 byte를 읽는다. 실패(reason에 영어 한 줄): 파일이 없거나 매니페스트와 다르거나 뺀 코드가 행과
// 다르면 CorruptData, 그 밖은 파일 오류와 ScriptProgram::LoadPack의 오류.
ROCKS_SCRIPTGAME_API Result<UniquePtr<ScriptProgram>>
ReadCookedScriptProgram(platform::FileSystem& files, StringView cookedRoot,
                        const ScriptProgramChoice& choice, StringBuilderBase& reason) noexcept;

} // namespace rocks
