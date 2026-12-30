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
#include <Engine/ClassAssetHolder.h>
#include <Engine/Engine.h>
#include <Engine/PendingClassSource.h>
#include <Meta/TypeSchema.h>
#include <ScriptGame/CookedScriptProgram.h>
#include <ScriptGame/ScriptProgram.h>
#include <ScriptGame/ScriptProgramHost.h>
#include <ScriptGame/ScriptRegistryBinder.h>
#include <ScriptWorld/ScriptSession.h>

namespace rocks {

class ScriptDirectorAssets;
class ScriptHeldAssets;

namespace config {
class ConfigContext;
} // namespace config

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
// 프로그램 위치(Docs/Design/SparksRelease.ko.md 5절): 출시 구성은 쿠킹 매니페스트의 묶음만 읽는다.
// 개발 구성은 아래 목록이 있으면 그것을, 기본 경로에 없으면 매니페스트의 묶음을 읽는다
// (ChooseScriptProgram). 묶음으로 시작한 게임은 ReloadProgram을 받지 않는다.
//
// 목록 위치(e-D5): 엔진 설정 `script.program_file`(부팅 값 — 시작 때 한 번 읽는다 — 상대
// 경로는 작업 폴더 기준이다, `asset.cooked_root`와 같다). 비면
// `<실행 파일 폴더>/../Sparks/Program.sparkprogram.json`(게임 출력 배치)이다. 기본 경로에 목록이
// 없고 묶음도 없으면 빈 프로그램(Info 한 줄 — Sparks 패키지 없는 게임)이고, 설정한 경로에 없으면
// 초기화 실패(NotFound)다. 읽기 실패(형식·섞인 읽기 Busy 포함)도 초기화 실패다(깨진 스크립트로
// 게임을 돌리지 않는다 — 원인은 Error 로그).
//
// 입력 사전은 창 방식이다(e-D3): 첫 Game World의 창(GameInstance)이 내놓는 액션 이름 사전을
// 쓴다. GameInstance 없이 만든 Game World는 첫 묶기가 NotFound로 실패한다.
//
// 프로그램 세대·session·bridge는 ScriptProgramHost가 가진다(35-EI6f.ko.md 32.103절 f3-D1 — 레벨
// 편집기와 같은 규칙). 이 Subsystem은 목록 경로·bridge 공급처·World 수명·프레임 끝 정리를 정한다.
//
// 임시 Registry(54-EI11.ko.md 54.3절): Engine의 TypeRegistry에 ScriptRegistryBinder를 건다. Sparks
// 클래스가 든 prefab을 펼칠 때(임시 Registry에서 객체를 만든다)와 Tryout이 레벨을 준비할 때 이
// session이 묶인 World의 문맥으로 링크한다.
//
// 스레드: Engine과 같은 게임 스레드 전용이다.
class ROCKS_SCRIPTGAME_API ScriptGameSubsystem final : public EngineSubsystem,
                                                       public ClassAssetHolder,
                                                       public PendingClassSource {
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
    //   - 읽을 곳을 정하지 못함은 ChooseScriptProgram의 오류(출시 구성에 목록을 설정함, 이 실행
    //     파일이 돌릴 묶음이 없음, 묶음 없이 쿠킹함).
    //   - 읽기 실패는 ScriptProgram::Load와 ReadCookedScriptProgram의 오류, 모듈 추가 거부는 그
    //     오류.
    //   - WorldService가 쓰는 에셋을 올리지 못함은 그 로드 오류(Docs/Design/SparksRelease.ko.md
    //     4.1.1절 — service는 레벨보다 먼저 만들어지므로 여기서 상주시켜 끝까지 쥔다).
    //   - Engine의 TypeRegistry에 다른 임시 Registry binder가 이미 걸려 있음 AlreadyExists.
    //   - 할당 실패 OutOfMemory.
    Result<void> Initialize(Engine& engine) noexcept override;

    // 놓아도 되는 옛 프로그램 세대를 놓는다(e-D9 S4). reload가 프로그램을 바꿨으면 새 프로그램이
    // 쓰는 에셋으로 바꿔 쥔다(올리지 못한 것은 Error 로그를 남기고 돈다).
    void OnFrameEnd(Engine& engine) noexcept override;

    // session이 world에 묶였으면 travel로 푼다(e-D7). 실패는 계약 위반 Fatal이다.
    void OnWorldDestroyed(Engine& engine, World& world) noexcept override;

    // session을 닫는다. 실패(Busy — 엔진 수명 소유자가 Sparks 타입 객체를 놓지 않았다)는 계약
    // 위반 Fatal이다(등록이 runtime 함수표를 가리켜 session을 소멸할 수 없다 — 34장 EI6e3b 리뷰
    // S1).
    void Deinitialize(Engine& engine) noexcept override;

    // 계약 키 `SubsystemKeyOf<ScriptSession>()`(e-D2)과 ScriptProgramHost·ClassAssetHolder·
    // PendingClassSource다.
    Span<const SubsystemKey> OuterObjectKeys() const noexcept override;
    void* FindOuterObject(SubsystemKey key) noexcept override;

    // 목록을 다시 읽어 reload를 요청한다(e-D9 — 적용은 프레임 끝, 정지 실행은 Cancel). 바뀌지 않은
    // 모듈은 지금 세대의 객체를 함께 쥔다(ScriptProgram::ShareUnchangedModules — runtime이 그
    // 객체를 계속 쓴다). 실패: Initialize 전 WrongContext, 읽기 실패는 요청하지 않고 앞 프로그램을
    // 유지한다(그 오류 — Warning 로그), 모듈 없는 목록과 쿠킹한 묶음으로 시작한 게임은
    // Unsupported, 할당 실패 OutOfMemory. 저장
    // 경로(Strata)가 부른다(EI6f).
    Result<void> ReloadProgram() noexcept;

    // 쿠킹하지 않은 레벨(Strata Tryout)의 클래스 classes가 쓰는 하드 에셋을 상주시켜 쥔다. 쿠킹한
    // 레벨은 자기 의존으로 쥐므로 부르지 않는다. 앞서 준 목록과 바꾸고, reload 뒤에는 새
    // 프로그램으로 다시 구한다. 엔진 클래스와 프로그램에 없는 클래스는 건너뛴다. 올리지 못한 에셋은
    // 하나씩 Error 로그로 남기고 나머지를 쥔 채 첫 오류를 돌려준다. 그 밖의 오류: Initialize
    // 전·에셋 Subsystem 없음 WrongContext, 할당 실패(앞 목록이 그대로다). 프레임 안에서도 기다려
    // 올린다(World Tick 안에서는 부르지 않는다).
    //
    // 사용 예(레벨을 준비하며): (void)scripts->HoldClassAssets(body.classTypes.View());
    Result<void> HoldClassAssets(Span<const TypeId> classes) noexcept;

    // 고른 GameDirector가 Sparks 클래스면 그 클래스가 쓰는 하드 에셋을 올려 쥔다(ClassAssetHolder —
    // GameInstance가 만들기 전에 부른다). 네이티브 클래스면 앞의 것을 놓는다. reload 뒤에는 새
    // 프로그램으로 다시 구한다. 에셋
    // Subsystem이 없으면 에셋 리터럴 자체를 쓸 수 없으므로 아무것도 하지 않는다.
    Result<void> HoldDirectorAssets(TypeId director) noexcept override;

    // 지금 프로그램의 클래스를 등록 전에 이름으로 찾는다(PendingClassSource — 설정이 고른 기본
    // GameDirector). Initialize 뒤에 부른다.
    Result<TypeId> FindPendingClass(StringView text, TypeId base,
                                    ClassReferenceTextFailure& why) const noexcept override;

    // 엔진 수명 session이다.
    ScriptSession& Session() noexcept {
        return host_.Session();
    }

    // 프로그램 세대의 소유자다. 외부 모듈을 넣고 빼는 쪽이 쓴다(ScriptProgramHost::
    // RequestExternal). 여닫기와 세대 정리(Open·Close·Collect)는 이 subsystem이 한다.
    ScriptProgramHost& ProgramHost() noexcept {
        return host_;
    }

    // session 목록의 프로그램이다(Initialize 뒤 — 적용된 reload가 바꾼다).
    const ScriptProgram* CurrentProgram() const noexcept {
        return host_.CurrentProgram();
    }

    // 읽은 목록 경로나 쿠킹한 묶음의 이름(`Project-<구분>`)이다(Initialize 뒤).
    StringView ProgramFile() const noexcept {
        return host_.ProgramFile();
    }

    // 쥔 프로그램 세대 수다(현재·대기 요청·옛 bytecode 보유 — 시험·진단).
    usize ProgramGenerationCount() const noexcept {
        return host_.ProgramGenerationCount();
    }

private:
    // 목록 경로를 정한다(e-D5). configured는 설정 값이다. 기본 경로를 모르면 빈 글자다.
    Result<String> ResolveProgramFile(StringView configured) noexcept;
    // 정한 곳의 프로그램으로 host를 연다.
    Result<void> OpenProgram(const ScriptProgramQuery& query, StringView cookedRoot,
                             const ScriptProgramBridges& bridges) noexcept;

    // 지금 프로그램의 WorldService와 classes가 쓰는 에셋으로 바꿔 쥔다.
    Result<void> HoldAssets(Span<const TypeId> classes) noexcept;

    Allocator& allocator_;
    ScriptProgramHost host_;
    // Engine의 TypeRegistry에 거는 임시 Registry binder다(host_를 빌린다 — 먼저 놓는다).
    UniquePtr<ScriptRegistryBinder> binder_;
    // Initialize 때 받은 Engine이다(기다려 올리는 구간을 연다).
    Engine* engine_ = nullptr;
    // 상주시킨 에셋, HoldClassAssets가 준 클래스, 그것을 구한 프로그램이다.
    UniquePtr<ScriptHeldAssets> held_;
    Array<TypeId> heldClasses_;
    const ScriptProgram* heldOf_ = nullptr;
    // 고른 Sparks Director가 쓰는 에셋이다(held_와 함께 생긴다).
    UniquePtr<ScriptDirectorAssets> director_;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::ScriptGameSubsystem, ROCKS_SCRIPTGAME_API)
