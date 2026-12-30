#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Guid.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <InputActions/ActionBindingHandle.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <ScriptWorld/ScriptSession.h>
#include <SparksVm/VmHost.h>

namespace rocks {

class ScriptAssetBridge;
class ScriptRuntime;

namespace input {
class ActionNameDictionary;
}

// `Input.StartContext`의 schema 함수 ID다(Docs/Design/ScriptRuntime/20-EI5c.ko.md 24.13절 c4b-D2 —
// schema의 Input 문맥 타입 `InputSystem`이 이 ID로 선언한다:
// `StartContext(context: InputContext, priority: int): InputContextHold?`).
inline constexpr Guid ScriptInputStartContextFunctionId{0x53494e50ull, 0x5354435801ull};
// 결과 타입 `InputContextHold`의 schema ID다(schema `held` 객체 타입 — 엔진 클래스가 없는 host 값
// 타입이다, c4b-D2).
inline constexpr Guid ScriptInputContextHoldTypeId{0x53494e50ull, 0x484f4c4401ull};
// 동시에 쥘 수 있는 입력 context 유지 자원 수 상한이다(c4b-D3 — 넘는 획득은 null과 Warning).
inline constexpr uint32 ScriptInputMaxContextHolds = 4096;

// Sparks 입력 bridge다(Docs/Design/ScriptRuntime/20-EI5c.ko.md 24.5절 c2-D5): ScriptSession 하나의
// 확장으로 runtime에 `InputAction` 리터럴 공급자(`Action("Jump")`), host 언어 함수
// `InputAction.Value`·`InputAction.Find`(24.11절 c4-D2 — 사전에 없으면 null), host 값 종류
// `InputAction`을 넣는다. 리터럴은 액션 이름 사전
// (InputActions 8.1절 — 보통 `GameInstance::ActionNames()`)의 번호를 host 값으로 만들고, `Value`는
// 부른 스크립트 instance의 플레이어(그 instance가 PlayerController 자신이거나 그 Component, 또는
// PlayerController가 조종하는 Pawn이거나 그 Component) 액션 평가 값이다. 플레이어가 없거나 World가
// 묶이지 않았으면 0 벡터다. 언어 이벤트 `InputAction.Started`·`Triggered`·`Ongoing`·`Completed`·
// `Cancelled`(24.8절 c3-D4 — `on Jump.Started()`·`await Jump.Started`)는 구독 instance의 소유
// Actor 입력 바인딩으로 묶여 그 instance에게만 온다: PlayerController는 PlayerController 층, 그 밖
// Actor는 그 Actor의 스크립트 입력 컴포넌트(Pawn 플레이어 입력 컴포넌트가 아닌 첫 InputComponent,
// 없으면 만든다 — 조종 Pawn은 Pawn 입력 층, 일반 Actor는 `EnableInput` 뒤에만 받는다).
//
// 사용 예:
//   ScriptInputBridge input(&gameInstance.ActionNames());
//   (void)session.AddExtension(input.Extension());   // session BindWorld 전에
//
// 입력 context 유지 자원(24.13절 c4b-D2–D4): host 정의 엔진 함수
// `Input.StartContext(context, priority)`가 부른 instance의 플레이어(위 `Value`와 같은 규칙)
// PlayerController에 InputContext 에셋을 넣고(`AddInputContext` — UE `AddMappingContext`) 유지 자원
// host 값 `InputContextHold`를 돌려준다. 그 값이 끝나면(블록 끝·필드 덮어쓰기·instance 비활성)
// `RemoveInputContext`로 뺀다. 획득 실패(플레이어 없음·에셋 해석 실패·priority가 int32 밖 등)는
// null과 원인 Warning이다. 에셋 bridge(assets)가 없으면 `StartContext`를 쓰는 모듈의 링크가
// WrongContext로 실패한다.
//
// 사용 예:
//   ScriptAssetBridge assets(&assetManager);
//   ScriptInputBridge input(&gameInstance.ActionNames(), &assets);
//   (void)session.AddExtension(assets.Extension());   // 에셋 bridge 먼저
//   (void)session.AddExtension(input.Extension());    // session BindWorld 전에
//
// 창 사전 방식(Docs/Design/ScriptRuntime/34-EI6e.ko.md e-D3·e3-D8): 사전을 직접 주지 않고 install
// 때 묶는 World(`session.SettingsWorld()`)의 바깥 창에서
// `SubsystemKeyOf<input::ActionNameDictionary>()`로 찾는다(GameInstance가 연 World면
// `GameInstance::ActionNames()`). 엔진 수명 소유자(ScriptGame)가 GameInstance보다 먼저 bridge를
// 만들 때 쓴다. 창에 사전이 없으면 install(첫 BindWorld)이 NotFound다.
//
// 사용 예:
//   ScriptInputBridge input(ScriptInputBridge::WindowActions, &assets);
//
// 수명: 사전·에셋 bridge와 이 bridge는 session보다 오래 산다. 한 bridge는 session 하나 전용이다
// (다른 session의 install은 InvalidArgument — 같은 session의 다시 묶기는 된다). 스레드: session과
// 같은 게임 스레드 전용이다.
class ROCKS_SCRIPTINPUT_API ScriptInputBridge final {
public:
    // session 확장 이름이다(ScriptSessionExtension::name).
    static constexpr StringView ExtensionName = "ScriptInput";

    // 창 사전 방식 생성자의 표지 타입·값이다.
    struct WindowActionsTag {};
    static constexpr WindowActionsTag WindowActions{};

    // actions가 null이면 사전이 없다(액션 리터럴·`InputAction.Value`를 쓰는 모듈의 링크가
    // WrongContext로 실패한다 — 원인 사유). assets가 null이면 에셋 bridge가
    // 없다(`Input.StartContext`를 쓰는 모듈의 링크가 WrongContext로 실패한다). 있으면 같은
    // session에 먼저 install해야 한다.
    explicit ScriptInputBridge(const input::ActionNameDictionary* actions,
                               ScriptAssetBridge* assets = nullptr) noexcept;

    // 창 사전 방식이다(e3-D8): runtime을 새로 만드는 install마다 묶는 World의 바깥 창에서 사전을
    // 찾는다. 없으면 install이 NotFound와 "the World's outer window has no input action dictionary;
    // open Game Worlds through a GameInstance"다. assets는 위 생성자와 같다.
    explicit ScriptInputBridge(WindowActionsTag, ScriptAssetBridge* assets = nullptr) noexcept;
    ScriptInputBridge(const ScriptInputBridge&) = delete;
    ScriptInputBridge& operator=(const ScriptInputBridge&) = delete;

    // ScriptSession::AddExtension에 넘길 확장이다(context = 이 bridge).
    ScriptSessionExtension Extension() noexcept;

    // 쓰는 사전이다(창 사전 방식이면 install이 찾은 사전 — 그 전에는 null).
    const input::ActionNameDictionary* Actions() const noexcept {
        return actions_;
    }

    // install한 session이다(아직 없으면 null).
    ScriptSession* Session() const noexcept {
        return session_;
    }

    // 살아 있는 phase 이벤트 묶음 수다(c3-D4 — (구독자, 발행자, phase)마다 하나, 시험·진단).
    usize BindingCount() const noexcept {
        return bindings_.Size();
    }

    // 살아 있는 입력 context 유지 자원 수다(c4b-D4 — 시험·진단).
    usize ContextHoldCount() const noexcept {
        return liveHolds_;
    }

    // null로 끝난 `Input.StartContext` 획득 수다(c4b-D3 — 시험·진단).
    uint64 ContextFailures() const noexcept {
        return contextFailures_;
    }

    // 확장 install이다(ScriptSessionInstall): 리터럴 공급자·언어 함수 둘·언어 이벤트 다섯·host
    // 값 종류를 runtime에 등록한다. 다른 session이면 InvalidArgument, 등록 실패는 그 오류이고
    // reason에 영어 한 줄 사유를 남긴다.
    static Result<void> Install(void* context, ScriptSession& session, ScriptRuntime& runtime,
                                StringBuilderBase& reason) noexcept;

    // viewer(VM 관찰 문맥 — 부른 instance의 VM handle) 쪽 플레이어의 액션 값이다(c-D5). 사전 밖
    // 번호·플레이어 없음·묶인 World 없음은 0 벡터다. `InputAction.Value`가 부르고 시험도 부른다.
    Vec3d ActionValue(uint32 action, uint64 viewer) const noexcept;

private:
    // (구독자, 발행자, phase) 묶음 하나다(c3-D4). target은 PlayerController(controllerLayer — 그
    // ActionBindings) 또는 InputComponent(그 Bindings)다.
    struct PhaseBinding {
        uint64 subscriber = 0;
        uint64 publisher = 0;
        uint64 phase = 0;
        uint32 count = 0;
        ObjectHandle target;
        bool controllerLayer = false;
        input::ActionBindingHandle handle;
    };

    // phase 언어 이벤트 통지다(ScriptLanguageEvent — install이 등록한다).
    static Result<void> ConnectPhase(void* context, uint64 phase, uint64 publisher,
                                     uint64 subscriber, const sparks::VmEventKey& key) noexcept;
    static void DisconnectPhase(void* context, uint64 phase, uint64 publisher,
                                uint64 subscriber) noexcept;

    // 묶음 표의 그 자리다(없으면 bindings_.Size()).
    usize FindBinding(uint64 subscriber, uint64 publisher, uint64 phase) const noexcept;
    // 입력 바인딩에서 지운다(대상이 이미 없거나 World가 없으면 아무 일도 하지 않는다).
    void RemoveInputBinding(const PhaseBinding& binding) noexcept;

    // 입력 context 유지 자원 칸이다(c4b-D3). host 값 번호 = 세대 << 칸 bit | 칸.
    struct ContextHold {
        ObjectHandle controller;
        AssetId asset;
        uint32 generation = 1;
        bool live = false;
    };

    // `Input.StartContext` host 정의 함수다(c4b-D2·D3).
    static Result<uint64> BindStartContext(void* context, StringView name, StringView descriptor,
                                           TypeId typeArgument, StringBuilderBase& reason) noexcept;
    static sparks::VmFaultKind CallStartContext(void* context, uint64 data,
                                                sparks::VmHostCall& call) noexcept;
    // host 값 종류 `InputContextHold`의 생존 질의·해제다(c4b-D4).
    static bool IsHoldAlive(void* context, uint64 index) noexcept;
    static void ReleaseHold(void* context, uint64 index) noexcept;
    // 획득을 null로 끝낸다(원인 Warning 한 줄 — c4b-D3).
    sparks::VmFaultKind FailStartContext(sparks::VmHostCall& call, StringView why) noexcept;
    // 빈 칸을 잡아 쥔다. 상한이면 CapacityExceeded, 할당 실패는 OutOfMemory다.
    Result<uint64> TakeHold(ObjectHandle controller, AssetId asset) noexcept;
    // 번호가 가리키는 살아 있는 칸이다(없으면 null).
    ContextHold* FindHold(uint64 index) noexcept;

    const input::ActionNameDictionary* actions_ = nullptr;
    ScriptAssetBridge* assets_ = nullptr;
    // 창 사전 방식이다(install이 actions_를 찾는다).
    bool windowActions_ = false;
    ScriptSession* session_ = nullptr;
    Array<PhaseBinding> bindings_;
    Array<ContextHold> holds_;
    usize liveHolds_ = 0;
    uint64 contextFailures_ = 0;
};

} // namespace rocks
