#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Engine/Engine.h>
#include <ScriptDebug/ScriptDebugObjects.h>
#include <ScriptDebug/ScriptDebugService.h>
#include <ScriptDebug/ScriptDebugWindowPump.h>

namespace rocks {

class ScriptRuntime;
class ScriptSession;
class World;

namespace config {

class ConfigContext;

} // namespace config

// `script.debug`와 `script.debug_wait`를 등록한다. 모듈 RegisterSettings가 부르고, 호스트 없이 설정
// 문맥을 만드는 시험도 부른다. 오류는 ConfigContext::Register와 같다.
ROCKS_SCRIPTDEBUG_API Result<void>
RegisterScriptDebugSettings(config::ConfigContext& context) noexcept;

// 게임의 스크립트 session을 디버거에 잇는다(Docs/Design/SparksDebugger.ko.md 5절, DB4).
// ScriptGameSubsystem을 쓰는 호스트가 Release가 아닌 빌드에서 함께 넣는다:
//
//   const EngineSubsystemType engineSubsystems[] = {ScriptGameSubsystem::Type(),
//                                                   ScriptDebugSubsystem::Type()};
//
// 이미 열린 서비스가 있으면(편집기의 Tryout) 그것에 묶고, 없으면 설정 `script.debug`가 켜진 때만
// 서비스를 연다. 둘 다 아니면 아무 일도 하지 않고 스크립트도 느려지지 않는다.
// `script.debug_wait`가 켜져 있으면 첫 World를 열 때 디버거가 붙어 시작하라고 할 때까지 기다린다.
//
// 스레드: Engine과 같은 게임 스레드 전용이다.
class ROCKS_SCRIPTDEBUG_API ScriptDebugSubsystem final : public EngineSubsystem {
public:
    // 생성 정보다(이름 "ScriptDebug", 의존 ScriptGameSubsystem).
    static EngineSubsystemType Type() noexcept;

    explicit ScriptDebugSubsystem(Allocator& allocator) noexcept;
    ~ScriptDebugSubsystem() override;
    ScriptDebugSubsystem(const ScriptDebugSubsystem&) = delete;
    ScriptDebugSubsystem& operator=(const ScriptDebugSubsystem&) = delete;

    // 서비스를 열지 못하면 Error 로그를 남기고 디버거 없이 계속한다. 실패: session 확장을 더하지
    // 못했다(ScriptSession::AddExtension), 할당 실패 OutOfMemory.
    Result<void> Initialize(Engine& engine) noexcept override;
    // 쌓인 요청을 처리한다.
    void OnFrameBegin(Engine& engine) noexcept override;
    void Deinitialize(Engine& engine) noexcept override;

    // 이 게임의 session이 디버거에 묶여 있는지다.
    bool IsBound() const noexcept {
        return bound_;
    }

private:
    // 멈춰 있는 동안 게임을 끝내라는 요청이 오면 이어 간다(Engine::IsExitPending).
    class Pump final : public ScriptDebugWindowPump {
    public:
        Engine* engine = nullptr;

    protected:
        bool IsQuitting() noexcept override {
            return engine != nullptr && engine->IsExitPending();
        }
    };

    static Result<void> Install(void* context, ScriptSession& session, ScriptRuntime& runtime,
                                StringBuilderBase& reason) noexcept;
    static void OnBound(void* context, ScriptSession& session, World& world) noexcept;
    static void OnClosed(void* context, ScriptRuntime& runtime) noexcept;
    // 설정이 켜져 있으면 이 게임의 서비스를 연다.
    Result<void> OpenOwnService() noexcept;
    void Unbind() noexcept;

    Allocator& allocator_;
    Pump pump_;
    UniquePtr<ScriptDebugService> own_;
    ScriptDebugService* service_ = nullptr; // own_이거나 프로그램의 것
    UniquePtr<ScriptDebugObjects> objects_;
    bool bound_ = false;
    bool waited_ = false; // 첫 World에서 디버거를 기다렸다(다음 레벨에서는 기다리지 않는다)
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::ScriptDebugSubsystem, ROCKS_SCRIPTDEBUG_API)
