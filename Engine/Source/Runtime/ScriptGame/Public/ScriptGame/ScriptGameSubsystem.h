#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Core/TypeKey.h>
#include <Engine/Engine.h>
#include <ScriptGame/ScriptProgram.h>
#include <ScriptWorld/ScriptSession.h>

namespace rocks {

namespace config {
class ConfigContext;
} // namespace config

class ScriptAssetBridge;
class ScriptAudioBridge;
class ScriptInputBridge;
class ScriptPrefabBridge;

// `script.*` CVar(`script.program_file` — e-D5)를 등록하고 콘솔 이름 영역 `script`를 더한다(이미
// 있으면 그대로). 모듈 RegisterSettings가 부르고, 호스트 없이 설정 문맥을 만드는 시험도 부른다.
// 오류는 ConfigContext::Register·RegisterConsoleRegion과 같다.
ROCKS_SCRIPTGAME_API Result<void>
RegisterScriptGameSettings(config::ConfigContext& context) noexcept;

// 게임 계층의 스크립트 session 소유자다(Docs/Design/ScriptRuntime/34-EI6e.ko.md 32.92절 e-D1·
// e-D5–e-D9). Engine 하나(게임 process 하나 또는 Tryout 세션 하나)에 ScriptSession 하나를 두고,
// 시작 때 Sparks 프로그램(`sparks build --program`이 쓴 목록과 모듈)을 읽어 묶음 순으로 session에
// 넣고, bridge 넷(에셋·입력·오디오·프리팹)을 확장으로 설치한다. World 창에는 계약 키
// `SubsystemKeyOf<ScriptSession>()`으로 session을 내놓아(11장 14절 — ScriptWorldSubsystem이 찾는다)
// Game World마다 묶이고, World가 끝날 때마다 travel로 풀며(runtime·모듈·클래스 등록 유지 — VM
// session 하나), Engine 종료 때 닫는다.
//
// 호스트 연결(e-D1 — 둘을 한 호스트 결정으로 묶는다):
//
//   const EngineSubsystemType engineSubsystems[] = {EngineAssetsSubsystemType(),
//                                                   ScriptGameSubsystem::Type()};
//   const WorldSubsystemType worldSubsystems[] = {ScriptWorldSubsystem::Type()};
//   engineConfig.subsystems = engineSubsystems;
//   gameConfig.worldSubsystems = worldSubsystems;    // GameInstanceConfig
//
// 프로그램 위치(e-D5): 엔진 설정 `script.program_file`(부팅 값 — 시작 때 한 번 읽는다 — 상대
// 경로는 작업 폴더 기준이다, `asset.cooked_root`와 같다). 비면
// `<실행 파일 폴더>/../Sparks/Program.sparkprogram.json`(게임 출력 배치)이다. 기본 경로에 목록이
// 없으면 빈 프로그램(Info 한 줄 — Sparks 패키지 없는 게임)이고, 설정한 경로에 없으면 초기화
// 실패(NotFound)다. 읽기 실패(형식·섞인 읽기 Busy 포함)도 초기화 실패다(깨진 스크립트로 게임을
// 돌리지 않는다 — 원인은 Error 로그).
//
// 입력 사전은 창 방식이다(e-D3): 첫 Game World의 창(GameInstance)이 내놓는 액션 이름 사전을
// 쓴다. GameInstance 없이 만든 Game World는 첫 묶기가 NotFound로 실패한다.
//
// 스레드: Engine과 같은 게임 스레드 전용이다.
class ROCKS_SCRIPTGAME_API ScriptGameSubsystem final : public EngineSubsystem {
public:
    // 생성 정보다(이름 "ScriptGame", 선택 의존 EngineAssetsSubsystem·AudioEngineSubsystem —
    // 순서만).
    static EngineSubsystemType Type() noexcept;

    explicit ScriptGameSubsystem(Allocator& allocator) noexcept;
    ~ScriptGameSubsystem() override;
    ScriptGameSubsystem(const ScriptGameSubsystem&) = delete;
    ScriptGameSubsystem& operator=(const ScriptGameSubsystem&) = delete;

    // 프로그램을 읽고 bridge·모듈을 session에 넣는다(e-D6 — 클래스 설명). 실패(모두 Error 로그):
    //   - 설정한 목록 없음 NotFound.
    //   - 엔진 설정 문맥 없음·목록 경로를 정할 수 없음(실행 파일 경로 없음) InvalidArgument.
    //   - 읽기 실패는 ScriptProgram::Load의 오류, 모듈 추가 거부는 그 오류.
    //   - 할당 실패 OutOfMemory.
    Result<void> Initialize(Engine& engine) noexcept override;

    // 놓아도 되는 옛 프로그램 세대를 놓는다(e-D9 S4).
    void OnFrameEnd(Engine& engine) noexcept override;

    // session이 world에 묶였으면 travel로 푼다(e-D7). 실패는 계약 위반 Fatal이다.
    void OnWorldDestroyed(Engine& engine, World& world) noexcept override;

    // session을 닫는다. 실패(Busy — 엔진 수명 소유자가 Sparks 타입 객체를 놓지 않았다)는 계약
    // 위반 Fatal이다(등록이 runtime 함수표를 가리켜 session을 소멸할 수 없다 — 34장 EI6e3b 리뷰
    // S1).
    void Deinitialize(Engine& engine) noexcept override;

    // 계약 키 `SubsystemKeyOf<ScriptSession>()`이다(e-D2).
    Span<const SubsystemKey> OuterObjectKeys() const noexcept override;
    void* FindOuterObject(SubsystemKey key) noexcept override;

    // 목록을 다시 읽어 reload를 요청한다(e-D9 — 적용은 프레임 끝, 정지 실행은 Cancel). 바뀌지 않은
    // 모듈은 지금 세대의 객체를 함께 쥔다(ScriptProgram::ShareUnchangedModules — runtime이 그
    // 객체를 계속 쓴다). 실패: Initialize 전 WrongContext, 읽기 실패는 요청하지 않고 앞 프로그램을
    // 유지한다(그 오류 — Warning 로그), 모듈 없는 목록 Unsupported, 할당 실패 OutOfMemory. 저장
    // 경로(Strata)가 부른다(EI6f).
    Result<void> ReloadProgram() noexcept;

    // 엔진 수명 session이다.
    ScriptSession& Session() noexcept {
        return session_;
    }

    // session 목록의 프로그램이다(Initialize 뒤 — 적용된 reload가 바꾼다).
    const ScriptProgram* CurrentProgram() const noexcept {
        return current_;
    }

    // 읽은 목록 경로다(Initialize 뒤).
    StringView ProgramFile() const noexcept {
        return programFile_.View();
    }

    // 쥔 프로그램 세대 수다(현재·대기 요청·옛 bytecode 보유 — 시험·진단).
    usize ProgramGenerationCount() const noexcept {
        return programs_.Size();
    }

private:
    // 목록 경로를 정한다(e-D5). configured는 설정 값이다.
    Result<void> ResolveProgramFile(StringView configured) noexcept;
    // 세대 하나를 programs_에 넣고 그 포인터를 돌려준다.
    Result<const ScriptProgram*> Keep(UniquePtr<ScriptProgram> program) noexcept;

    Allocator& allocator_;
    // 선언 순서가 소멸 역순이다: session이 먼저 사라지고(bridge·프로그램보다 짧게 산다) bridge,
    // 프로그램이 뒤에 사라진다.
    Array<UniquePtr<ScriptProgram>> programs_;
    UniquePtr<ScriptAssetBridge> assets_;
    UniquePtr<ScriptInputBridge> input_;
    UniquePtr<ScriptAudioBridge> audio_;
    UniquePtr<ScriptPrefabBridge> prefab_;
    ScriptSession session_;
    String programFile_;
    // session 목록의 세대와 대기 reload 요청의 세대다(programs_ 안 — 없으면 null).
    const ScriptProgram* current_ = nullptr;
    const ScriptProgram* pending_ = nullptr;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::ScriptGameSubsystem, ROCKS_SCRIPTGAME_API)
