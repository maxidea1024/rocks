#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Core/TypeKey.h>
#include <ScriptGame/ScriptBridgeCatalog.h>
#include <ScriptGame/ScriptProgram.h>
#include <ScriptWorld/ScriptSession.h>

namespace rocks {

class AssetManager;
class ScriptAssetBridge;
class ScriptAssetLookup;
class ScriptAudioBridge;
class ScriptInputBridge;
class ScriptPrefabBridge;
class ScriptRenderingBridge;
class ScriptSaveBridge;
class ScriptStreamingBridge;
class ScriptTerrainBridge;
class SaveGameSubsystem;
class WorldSaveEngineSubsystem;

namespace input {
class ActionNameDictionary;
} // namespace input

// ScriptProgramHost가 session에 넣는 bridge들의 공급처다(Docs/Design/ScriptRuntime/35-EI6f.ko.md
// 32.103절 f3-D1). 게임(ScriptGame)은 Engine 에셋 manager와 창 사전 방식을, 레벨 편집기(Strata)는
// 셸 에셋 manager와 셸이 빌드한 액션 사전을 준다.
struct ScriptProgramBridges {
    // 에셋 리터럴을 풀고 로드하는 manager다. null이고 editAssets도 null이면 에셋 bridge가 그 사유로
    // 에셋 리터럴을 거부한다.
    AssetManager* assets = nullptr;
    // 편집 모드의 에셋 조회다(레벨 편집기·쿠킹 — ScriptAssetBridge 편집 모드,
    // Docs/Design/ScriptRuntime/51-EditAssets.ko.md ea-D2). 있으면 상주하지 않은 에셋도 필드 값으로
    // 받고, assets 없이도 에셋 리터럴이 링크된다. 게임은 null이다.
    const ScriptAssetLookup* editAssets = nullptr;
    // 액션 이름 사전이다(windowActions가 거짓일 때). null이면 액션 리터럴을 쓰는 모듈의 링크가
    // 거부된다(ScriptInputBridge 계약).
    const input::ActionNameDictionary* actions = nullptr;
    // 참이면 사전을 묶는 World의 바깥 창에서 찾는다(ScriptInputBridge::WindowActions — 게임).
    // actions와 함께 쓰지 않는다(둘 중 하나 — Open이 InvalidArgument로 거부한다).
    bool windowActions = false;
    // `Saves`가 쓰는 subsystem이다. null이면(쿠킹·레벨 편집) 저장 함수를 쓰는 모듈은 링크되고
    // 부르면 실패한다(SaveGame SV-D22).
    SaveGameSubsystem* saves = nullptr;
    // `Saves.RestoreWorld`가 쓰는 subsystem이다. null이면 그 요청이 실패한다(SaveGame SV-D38).
    WorldSaveEngineSubsystem* worldSaves = nullptr;
    // 플러그인 모듈이 올린 bridge 목록이다(모듈 로더의 호스트 서비스). host보다 오래 산다. null이면
    // 엔진 bridge만 넣고, 플러그인의 host 정의 함수를 쓰는 모듈은 링크가 거부된다.
    const ScriptBridgeCatalog* catalog = nullptr;
};

// ScriptProgramHost::Open이 목록 없음을 어떻게 다룰지다.
enum class ScriptProgramMissing : uint8 {
    // 목록이 없으면 빈 프로그램이다(Info 한 줄 — 게임 기본 경로, 레벨 편집기).
    Empty,
    // 목록이 없으면 Open 실패(NotFound)다(게임 설정 경로).
    Fail,
};

// 게임 쪽 프로그램을 바꾸는 reload를 요청하기 전에 묻는다(ScriptProgramHost::SetGameReloadGate).
// next는 새 게임 프로그램이다. 실패를 돌려주면 reload를 요청하지 않는다(reason에 영어 한 줄).
using ScriptProgramGate = Result<void> (*)(void* context, const ScriptProgram& next,
                                           StringBuilderBase& reason) noexcept;

// Sparks 프로그램 세대와 그것을 실행하는 ScriptSession 하나의 소유자다(Docs/Design/ScriptRuntime/
// 35-EI6f.ko.md 32.102절 f3-D1·32.103절 — 34장 32.92절 e-D6–e-D9의 세대 규칙을 게임과 레벨 편집기가
// 함께 쓴다). 목록(`sparks build --program`이 쓴 Program.sparkprogram.json)을 읽어 묶음 순으로
// session에 넣고, bridge들을 확장으로 설치하고, 다시 읽은 목록을 reload로 요청하고, 옛 bytecode를
// 놓은 세대를 정리한다. World 묶기·풀기와 reload 적용 시점은 소유자가 정한다(게임은 World 프레임
// 끝, 편집기는 셸 Tick의 CheckIdle 구간).
//
// 사용 예(게임 — ScriptGameSubsystem):
//   ScriptProgramHost host(allocator);
//   ScriptProgramBridges bridges{&assets.Manager(), nullptr, true};
//   (void)host.Open(programFile, bridges, ScriptProgramMissing::Empty);
//   ... 저장 compile 뒤: (void)host.ReloadProgram();
//   ... 프레임 끝(session이 적용한 뒤): host.Collect();
//   ... 종료: (void)host.Close();
//
// 수명: host가 session·bridge·프로그램을 가진다. Open은 한 번이고, Close가 성공한 뒤에만 소멸할
// 수 있다(등록이 runtime 함수표를 가리킨다 — ScriptSession 계약, 열린 채 소멸은 Fatal). 프로그램을
// 처음부터 다시 세우려면(f3-D9) 닫고 새 host를 만든다. 스레드: session과 같은 스레드 전용이다.
//
// 합류 host(Docs/Design/ScriptRuntime/38-EI6f3b.ko.md 32.129절 b2-D2 — 임시 Registry 묶기)는
// OpenJoined로 연 host다: parent의 지금 세대와 bridge 설정을 빌리고 자기 bridge들을 만든다.
//   ScriptProgramHost joined(allocator, parent.Session().TypeShare());
//   if (joined.OpenJoined(parent)) { (void)joined.Session().BindRegistry(...); }
//   ... (void)joined.Session().ReleaseRegistry(registry); (void)joined.Close();
class ROCKS_SCRIPTGAME_API ScriptProgramHost final {
public:
    // share는 session에 넘기는 클래스 등록 공유 객체다(ScriptSession 생성자와 같다 — null이면 공유
    // 없음).
    explicit ScriptProgramHost(Allocator& allocator, ScriptTypeShare* share = nullptr) noexcept;
    ~ScriptProgramHost();
    ScriptProgramHost(const ScriptProgramHost&) = delete;
    ScriptProgramHost& operator=(const ScriptProgramHost&) = delete;

    // programFile의 목록을 읽고 bridge·모듈을 session에 넣는다(묶이지 않은 session — 첫 BindWorld가
    // 등록한다). 실패(모두 Error 로그): 두 번째 Open WrongContext, missing이 Fail인데 목록 없음
    // NotFound, windowActions와 actions를 함께 줌 InvalidArgument, 읽기 실패는
    // ScriptProgram::Load의 오류, bridge 설치·모듈 추가 거부는 그 오류, 할당 실패 OutOfMemory.
    // 실패한 host는 Close한 뒤 버린다.
    Result<void> Open(StringView programFile, const ScriptProgramBridges& bridges,
                      ScriptProgramMissing missing) noexcept;

    // 이미 읽은 program으로 연다(쿠킹한 묶음, 스크립트 없는 출시 게임 — Docs/Design/
    // SparksRelease.ko.md 5절). source는 ProgramFile과 로그에 적는 이름이다. 파일을 다시 읽지
    // 않으므로 ReloadProgram은 Unsupported다. 실패는 Open과 같다(program이 null이면
    // InvalidArgument).
    Result<void> OpenLoaded(UniquePtr<ScriptProgram> program, StringView source,
                            const ScriptProgramBridges& bridges) noexcept;

    // parent의 지금 세대(CurrentProgram)와 bridge 설정(Bridges)으로 연다(32.129절 b2-D2·R4):
    // 프로그램을 다시 읽지 않고 parent 세대를 빌리며(같은 모듈 객체라 공유 객체 합류의 경로·
    // contentHash가 같다), bridge들은 새로 만든다(bridge 하나는 session 하나만 섬긴다). parent의
    // 합류 수를 올리고 Close가 내린다 — 합류가 있는 동안 parent Close는 Busy, Collect는 세대를
    // 놓지 않는다. parent가 이미 적용한 reload는 Collect 전이라도 지금 세대로 친다.
    // 실패(Error 로그): 두 번째 열기·parent 미열림·자기 자신 WrongContext, bridge
    // 설치·모듈 추가 거부는 그 오류. 수명: parent보다 먼저 닫는다.
    Result<void> OpenJoined(ScriptProgramHost& parent) noexcept;

    // 목록을 다시 읽어 reload를 요청한다(e-D9 — 정지 실행은 Cancel). 바뀌지 않은 모듈은 지금 세대의
    // 객체를 함께 쥔다(ScriptProgram::ShareUnchangedModules). 대기 요청이 있으면 새 요청이 칸을
    // 덮는다(덮인 세대는 Collect가 놓는다). 먼저 풀린 대기 요청을 정리해(Collect 첫 단계) 바뀌지
    // 않은 모듈의 기준이 실제 적용된 세대가 되게 한다(Collect 없이 다시 불러도 적용된 세대를 놓지
    // 않는다). 실패: 열기 전·합류 host WrongContext, 읽기 실패는 요청하지 않고
    // 앞 프로그램을 유지한다(그 오류 — Warning 로그), 모듈 없는 목록과 OpenLoaded로 연 host는
    // Unsupported, 할당 실패 OutOfMemory.
    Result<void> ReloadProgram() noexcept;

    // 외부 모듈의 프로그램 전체를 externals(적재 순)로 바꾸는 reload를 요청한다(Docs/Design/
    // SparksRelease.ko.md 7.4절). 게임 쪽 프로그램은 그대로이고, 빈 목록은 외부 모듈을 모두
    // 뺀다. externals의 모듈 객체를 함께 쥐므로 부른 뒤 externals를 놓아도 된다. 적용과 거부는
    // ReloadProgram과 같은 자리에서 일어나고, 거부되면 앞 외부 모듈이 남는다. 대기 요청이 있으면
    // 그 게임 쪽 프로그램에 붙인 새 요청이 칸을 덮는다. OpenLoaded로 연 host도 된다.
    // 실패(reason에 영어 한 줄, 아무것도 바꾸지 않는다): 열기 전·합류 host WrongContext, 그 밖은
    // ScriptProgram::Merge와 ScriptSession::RequestReload의 오류.
    //
    // 사용 예:
    //   const ScriptProgram* const externals[] = {&racing.Program()};
    //   (void)host.RequestExternal(externals, reason);
    Result<void> RequestExternal(Span<const ScriptProgram* const> externals,
                                 StringBuilderBase& reason) noexcept;

    // 마지막으로 요청한 프로그램이다: 대기 요청이 있으면 그 세대, 없으면 CurrentProgram이다. 새로
    // 더할 모듈을 무엇과 맞춰 볼지 정할 때 쓴다. 열기 전에는 null이다.
    const ScriptProgram* RequestedProgram() const noexcept {
        return pending_ != nullptr && session_.ReloadPending() ? pending_ : CurrentAfterSettle();
    }

    // ReloadProgram이 새 게임 프로그램을 요청하기 전에 묻는 함수를 둔다(null이면 묻지 않는다).
    // context는 host나 다음 SetGameReloadGate까지 산다.
    void SetGameReloadGate(ScriptProgramGate gate, void* context) noexcept {
        gate_ = gate;
        gateContext_ = context;
    }

    // 세대를 정리한다(32.103절 f3-D1 — 게임은 프레임 끝, 편집기는 적용 직후): 대기 요청이 풀렸으면
    // 적용이면 현재 세대로 옮기고 거부면 버린다. 현재·대기 밖 세대는 runtime이 옛 bytecode를 놓은
    // 뒤 한꺼번에 놓는다.
    void Collect() noexcept;

    // session을 닫는다(열지 않았거나 Open이 실패했어도 부른다). 실패는 ScriptSession::Close와
    // 같다(Busy — Sparks 객체가 남았다). 합류 host가 열려 있어도 Busy다(32.129절 R4 — Error 로그).
    // 성공하면 IsOpen이 거짓이다(합류 host면 parent 합류 수를 내린다).
    Result<void> Close() noexcept;

    // 열렸는지다(Open 성공 뒤·Close 전).
    bool IsOpen() const noexcept {
        return current_ != nullptr;
    }

    ScriptSession& Session() noexcept {
        return session_;
    }

    // session 목록의 프로그램이다(열린 동안 — 적용된 reload가 바꾼다).
    const ScriptProgram* CurrentProgram() const noexcept {
        return current_;
    }

    // 지금 도는 게임 프로그램이다: CurrentProgram에서 외부 모듈을 뺀 것이고, 선언 묶음
    // (ScriptProgram::Declarations)은 여기에만 있다. 합류 host와 열기 전에는 null이다. 다음
    // Collect나 reload 요청까지 유효하다.
    const ScriptProgram* GameProgram() const noexcept {
        const bool applied = pending_ != nullptr && !session_.ReloadPending() &&
                             session_.LastReload().error == ErrorCode::None;
        return (applied ? pendingParts_ : parts_).game.Get();
    }

    // Open이 받은 bridge 설정이다(OpenJoined는 parent 것 — 열기 전이면 기본값).
    const ScriptProgramBridges& Bridges() const noexcept {
        return bridges_;
    }

    // 이 host 세대를 빌려 열린 합류 host 수다(32.129절 R4).
    usize JoinedCount() const noexcept {
        return joined_;
    }

    // 읽은 목록 경로다(Open 뒤).
    StringView ProgramFile() const noexcept {
        return programFile_.View();
    }

    // 쥔 프로그램 세대 수다(현재·대기 요청·옛 bytecode 보유 — 시험·진단).
    usize ProgramGenerationCount() const noexcept {
        return programs_.Size();
    }

private:
    // 세대 하나를 programs_에 넣고 그 포인터를 돌려준다.
    Result<const ScriptProgram*> Keep(UniquePtr<ScriptProgram> program) noexcept;
    // 프로그램의 두 쪽이다. 세대(programs_)는 둘을 합친 것이다.
    struct Parts {
        UniquePtr<ScriptProgram> game;     // 목록이나 묶음에서 읽은 게임 프로그램
        UniquePtr<ScriptProgram> external; // 외부 모듈(없으면 빈 프로그램)
    };

    // parts를 합쳐 세대로 넣고 reload를 요청한다. 실패하면 아무것도 바꾸지 않는다.
    Result<void> RequestParts(Parts parts, StringBuilderBase& reason) noexcept;
    // 대기 요청이 풀렸지만 아직 정리하지 않은 때도 맞는 현재 세대다.
    const ScriptProgram* CurrentAfterSettle() const noexcept;
    // 풀린 대기 요청을 정리한다: 적용이면 현재 세대로 옮기고 거부면 버린다(Collect 첫 단계).
    void SettlePending() noexcept;
    // 여는 두 길의 공통 앞부분과 뒷부분이다: 두 번째 열기·잘못된 bridge를 거부하고 이름을 적는다.
    // program을 첫 세대로 삼아 bridge와 모듈을 session에 넣는다.
    Result<void> Begin(StringView source, const ScriptProgramBridges& bridges) noexcept;
    Result<void> Adopt(UniquePtr<ScriptProgram> program,
                       const ScriptProgramBridges& bridges) noexcept;
    // bridge들을 만들어 session 확장으로 넣는다. 엔진 것 뒤에 플러그인 것이다.
    Result<void> InstallBridges(const ScriptProgramBridges& bridges) noexcept;
    Result<void> InstallPluginBridges(const ScriptBridgeCatalog& catalog) noexcept;

    Allocator& allocator_;
    // 선언 순서가 소멸 역순이다: session이 먼저 사라지고(bridge·프로그램보다 짧게 산다) bridge,
    // 프로그램이 뒤에 사라진다.
    Array<UniquePtr<ScriptProgram>> programs_;
    UniquePtr<ScriptAssetBridge> assets_;
    UniquePtr<ScriptInputBridge> input_;
    UniquePtr<ScriptAudioBridge> audio_;
    UniquePtr<ScriptRenderingBridge> rendering_;
    UniquePtr<ScriptPrefabBridge> prefab_;
    UniquePtr<ScriptSaveBridge> saves_;
    UniquePtr<ScriptStreamingBridge> streaming_;
    UniquePtr<ScriptTerrainBridge> terrain_;
    // 플러그인 bridge다. 엔진 bridge를 쓰므로 그보다 먼저 사라진다.
    Array<UniquePtr<ScriptSessionBridge>> plugins_;
    ScriptSession session_;
    String programFile_;
    // session 목록의 세대와 대기 reload 요청의 세대다(programs_ 안 — 없으면 null).
    const ScriptProgram* current_ = nullptr;
    const ScriptProgram* pending_ = nullptr;
    // current_와 pending_의 두 쪽이다(합류 host는 비어 있다).
    Parts parts_;
    Parts pendingParts_;
    ScriptProgramGate gate_ = nullptr;
    void* gateContext_ = nullptr;
    // Open을 불렀는지다(성공·실패 모두 — 두 번째 Open 거부).
    bool opened_ = false;
    // 목록 파일에서 읽었는지다(다시 읽을 수 있다).
    bool reloadable_ = false;
    ScriptProgramBridges bridges_{};
    // 합류 host면 세대를 빌린 parent다(Close가 합류 수를 내린다).
    ScriptProgramHost* parent_ = nullptr;
    usize joined_ = 0;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::ScriptProgramHost, ROCKS_SCRIPTGAME_API)
