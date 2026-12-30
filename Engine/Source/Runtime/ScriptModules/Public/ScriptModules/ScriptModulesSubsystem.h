#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Core/TypeKey.h>
#include <Engine/Engine.h>
#include <ScriptModules/ScriptModuleFile.h>
#include <ScriptModules/ScriptModuleTrust.h>
#include <ScriptRuntime/ScriptModuleStanding.h>

namespace rocks {

class ScriptGameSubsystem;
class ScriptProgram;
class ScriptProgramHost;

namespace config {
class ConfigContext;
} // namespace config

// `sparks.modules.enabled`(부팅, 기본 거짓)와 콘솔 명령 `sparks.modules.list`·`load`·`unload`를
// 등록한다. 모듈 RegisterSettings가 부르고, 호스트 없이 설정 문맥을 만드는 시험도 부른다. 오류는
// ConfigContext::Register·RegisterConsoleRegion과 같다.
ROCKS_SCRIPTMODULES_API Result<void>
RegisterScriptModuleSettings(config::ConfigContext& context) noexcept;

// 외부 모듈 하나의 상태다.
enum class ScriptModuleState : uint8 {
    // 적용을 기다린다. 첫 World가 묶이기 전에는 권한을 볼 수 없어 여기 머문다.
    Loading,
    // 프로그램에 들어 있다.
    Loaded,
    // 객체를 끝내고 프로그램에서 빼는 중이다. 이 모듈의 객체를 새로 만들지 못한다.
    Unloading,
    // 한도 안에 내리지 못했다. World가 바뀌거나 Unload를 다시 부르면 이어 간다.
    Stuck,
    // 적재하지 못했다. 프로그램에는 없고 사유만 남는다. 같은 이름의 Load나 Unload가 지운다.
    Failed
};

// 상태 이름이다(정적 문자열, 예: "Loaded").
ROCKS_SCRIPTMODULES_API const char* ScriptModuleStateName(ScriptModuleState state) noexcept;

// ScriptModulesSubsystem의 목록 한 줄이다. 글자는 다음 Load·Unload나 프레임 끝까지 유효하다.
struct ScriptModuleStatus {
    StringView name;
    ScriptModuleState state = ScriptModuleState::Loading;
    // 마지막으로 이루지 못한 일의 사유다(영어 한 줄, 없으면 비었다).
    StringView reason;
    uint64 contentVersion = 0;
    ScriptPermissions permissions = ScriptPermissions::None;
    bool isSigned = false;
};

// 게임을 배포한 뒤 따로 배포한 Sparks 모듈(모드)을 실행 중에 넣고 뺀다(Docs/Design/
// SparksRelease.ko.md 7절). 넣고 빼는 것은 script reload이므로 결과가 늦게 정해진다: Load가
// 성공하면 모듈은 Loading이고, 다음 프레임들에서 Loaded나 Failed가 된다.
//
// 이 실행 파일의 정책(build::CurrentScriptPolicy)이 외부 모듈을 받고 `sparks.modules.enabled`가
// 참이어야 적재한다. 폴더를 훑어 스스로 적재하지 않는다. 어떤 모듈을 언제 켤지는 게임(모드 메뉴)이
// 정한다.
//
// 호스트 연결: ScriptModules 모듈이 엔진 Subsystem catalog에 올린다. ScriptGameSubsystem이 있고
// EngineConfig::moduleSubsystems가 참인 Engine에 생긴다.
//
// 사용 예:
//   auto* modules = engine.GetSubsystem<ScriptModulesSubsystem>();
//   StringBuilder<256> reason(allocator);
//   if (auto loading = modules->LoadFile("Mods/Racing.rsmd", reason); !loading) {
//       // reason을 보여 준다. 남은 것은 없다.
//   }
//   ...
//   ScriptModuleStatus status;
//   if (modules->FindModule("Racing", status) && status.state == ScriptModuleState::Failed) {
//       // status.reason
//   }
//   (void)modules->Unload("Racing", reason);
//
// 스레드: Engine과 같은 게임 스레드 전용이다.
class ROCKS_SCRIPTMODULES_API ScriptModulesSubsystem final : public EngineSubsystem {
public:
    // 내리기를 시도하는 프레임 수다(객체가 끝나기를 기다리거나, 거부된 요청을 다시 한다). 넘으면
    // Stuck이다.
    static constexpr uint32 UnloadFrameLimit = 120;

    // 생성 정보다(이름 "ScriptModules", 필수 의존 ScriptGameSubsystem).
    static EngineSubsystemType Type() noexcept;

    // 신뢰하는 서명 키를 등록한다(null이면 뺀다). 게임 시작 코드가 Load보다 먼저 한 번 부른다.
    // trust와 그것이 가리키는 배열은 다음 등록까지 살아야 한다(보통 정적 상수). 어느 스레드에서
    // 불러도 된다.
    static void SetModuleTrust(const ScriptModuleTrust* trust) noexcept;

    explicit ScriptModulesSubsystem(Allocator& allocator) noexcept;
    ~ScriptModulesSubsystem() override;
    ScriptModulesSubsystem(const ScriptModulesSubsystem&) = delete;
    ScriptModulesSubsystem& operator=(const ScriptModulesSubsystem&) = delete;

    Result<void> Initialize(Engine& engine) noexcept override;
    void OnFrameEnd(Engine& engine) noexcept override;
    void OnWorldDestroyed(Engine& engine, World& world) noexcept override;
    void Deinitialize(Engine& engine) noexcept override;

    // 파일 byte(`.rsmd`나 `.sparkmod`)의 name 모듈을 넣는다. 부른 뒤 bytes는 놓아도 된다. 성공하면
    // 모듈은 Loading이다. 실패(reason에 영어 한 줄, 아무것도 남지 않는다):
    //   - `sparks.modules.enabled`가 거짓이면 PermissionDenied.
    //   - 파일을 열지 못하면 OpenScriptModuleFile의 오류.
    //   - 같은 이름의 모듈이 있거나(Failed는 바꾼다) 모듈 경로가 이미 있으면 AlreadyExists.
    //   - 이 실행 파일이 돌릴 코드를 뺐거나, 게임과 뺀 코드가 다르거나, 모듈을 만들 때 본 게임의
    //     interface가 지금 게임과 다르면 Unsupported(모듈을 다시 만든다).
    //   - 자기보다 권한이 많은 외부 모듈을 쓰면 PermissionDenied.
    //   - 모듈이 권한 밖의 기능을 쓰면 PermissionDenied. World가 묶여 있지 않으면 묶인 뒤에 보고
    //     Failed로 알린다.
    //   - 할당 실패 OutOfMemory.
    Result<void> Load(StringView name, Span<const uint8> bytes, StringBuilderBase& reason) noexcept;

    // path 파일을 읽어 Load한다. 모듈 이름은 확장자를 뺀 파일 이름이다. 파일이 없으면 NotFound,
    // 읽기 실패는 그 원인이고, 나머지는 Load와 같다. 게임 스레드에서 파일을 읽는다.
    Result<void> LoadFile(StringView path, StringBuilderBase& reason) noexcept;

    // name 모듈을 내리기 시작한다. 그 모듈의 객체를 끝낸 뒤 프로그램에서 빼고, 끝나면 목록에서
    // 사라진다. 아직 요청하지 않은 Loading과 Failed는 바로 지운다. 이미 내리는 중이면 성공이다.
    // 실패(reason에 영어 한 줄): 없는 이름 NotFound, 다른 외부 모듈이 쓰거나 적재를 적용하는 중이면
    // Busy.
    Result<void> Unload(StringView name, StringBuilderBase& reason) noexcept;

    // 모듈 목록이다(적재를 부른 순). index는 ModuleCount() 미만이다.
    usize ModuleCount() const noexcept {
        return modules_.Size();
    }

    ScriptModuleStatus Module(usize index) const noexcept;

    // name 모듈의 상태를 out에 둔다. 없으면 거짓이다.
    bool FindModule(StringView name, ScriptModuleStatus& out) const noexcept;

private:
    struct Entry;

    Entry* Find(StringView name) const noexcept;
    void Remove(const Entry& entry) noexcept;
    // 모듈들이 이 실행 파일과 지금 게임에 맞는지 본다. queued면 아직 요청하지 않은 모듈도 있는
    // 것으로 본다.
    Result<void> CheckProgram(const OpenedScriptModule& module, bool queued,
                              StringBuilderBase& reason) const noexcept;
    Result<void> CheckInterfaces(const OpenedScriptModule& module, bool queued,
                                 StringBuilderBase& reason) const noexcept;
    // 권한을 본다. World가 묶여 있어야 한다.
    Result<void> CheckAccess(const OpenedScriptModule& module,
                             StringBuilderBase& reason) const noexcept;
    // 넣은 모듈에서 without을 빼고 with를 더한 목록으로 reload를 요청한다.
    Result<void> Request(const Entry* with, const Entry* without,
                         StringBuilderBase& reason) noexcept;

    // 요청한 변경의 결과를 반영한다.
    void Settle() noexcept;
    // 한 걸음 나아간다. reload를 요청했으면 참이다.
    bool StepLoad(Entry& entry) noexcept;
    bool StepUnload(Entry& entry) noexcept;
    // entry의 객체를 끝내고 남은 수를 돌려준다. 이번 프레임에 볼 수 없으면 0이 아니다.
    usize EndObjects(const Entry& entry) noexcept;
    // 끝낸 객체를 World가 회수했는지 본다. 처음 부를 때 회수를 요청한다. 회수 전에는 객체가 클래스
    // 등록을 쥐고 있어 모듈을 빼지 못한다.
    bool ObjectsReclaimed(Entry& entry) noexcept;
    void Fail(Entry& entry, StringView reason) noexcept;
    void MarkStuck(Entry& entry) noexcept;

    // 게임 쪽 프로그램을 바꾸기 전에 넣은 모듈의 interface가 그대로인지 본다(ScriptProgramGate).
    static Result<void> AllowGameReload(void* context, const ScriptProgram& next,
                                        StringBuilderBase& reason) noexcept;
    // 모듈 경로의 상태다(ScriptModuleStandingSource).
    static ScriptModuleStanding FindStanding(void* context, StringView path) noexcept;

    Allocator& allocator_;
    ScriptProgramHost* host_ = nullptr;
    config::ConfigContext* boundSettings_ = nullptr;
    // 부른 순의 모듈이다. 넣은 모듈의 프로그램 순서도 이 순서다.
    Array<UniquePtr<Entry>> modules_;
    // reload로 넣거나 빼는 중인 모듈이다(한 번에 하나).
    Entry* changing_ = nullptr;
    bool enabled_ = false;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::ScriptModulesSubsystem, ROCKS_SCRIPTMODULES_API)
