#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <ScriptWorld/ScriptSession.h>

namespace rocks {

class ScriptRuntime;

namespace input {
class ActionNameDictionary;
}

// Sparks 입력 bridge다(Docs/Design/ScriptRuntime/20-EI5c.ko.md 24.5절 c2-D5): ScriptSession 하나의
// 확장으로 runtime에 `InputAction` 리터럴 공급자(`Action("Jump")`), host 언어 함수
// `InputAction.Value`, host 값 종류 `InputAction`을 넣는다. 리터럴은 액션 이름 사전
// (InputActions 8.1절 — 보통 `GameInstance::ActionNames()`)의 번호를 host 값으로 만들고, `Value`는
// 부른 스크립트 instance의 플레이어(그 instance가 PlayerController 자신이거나 그 Component, 또는
// PlayerController가 조종하는 Pawn이거나 그 Component) 액션 평가 값이다. 플레이어가 없거나 World가
// 묶이지 않았으면 0 벡터다.
//
// 사용 예:
//   ScriptInputBridge input(&gameInstance.ActionNames());
//   (void)session.AddExtension(input.Extension());   // session BindWorld 전에
//
// 수명: 사전과 bridge는 session보다 오래 산다. 한 bridge는 session 하나 전용이다(다른 session의
// install은 InvalidArgument — 같은 session의 다시 묶기는 된다). 스레드: session과 같은 게임 스레드
// 전용이다.
class ROCKS_SCRIPTINPUT_API ScriptInputBridge final {
public:
    // session 확장 이름이다(ScriptSessionExtension::name).
    static constexpr StringView ExtensionName = "ScriptInput";

    // actions가 null이면 사전이 없다(액션 리터럴·`InputAction.Value`를 쓰는 모듈의 링크가
    // WrongContext로 실패한다 — 원인 사유).
    explicit ScriptInputBridge(const input::ActionNameDictionary* actions) noexcept;
    ScriptInputBridge(const ScriptInputBridge&) = delete;
    ScriptInputBridge& operator=(const ScriptInputBridge&) = delete;

    // ScriptSession::AddExtension에 넘길 확장이다(context = 이 bridge).
    ScriptSessionExtension Extension() noexcept;

    const input::ActionNameDictionary* Actions() const noexcept {
        return actions_;
    }

    // install한 session이다(아직 없으면 null).
    ScriptSession* Session() const noexcept {
        return session_;
    }

    // 확장 install이다(ScriptSessionInstall): 리터럴 공급자·언어 함수·host 값 종류를 runtime에
    // 등록한다. 다른 session이면 InvalidArgument, 등록 실패는 그 오류이고 reason에 영어 한 줄
    // 사유를 남긴다.
    static Result<void> Install(void* context, ScriptSession& session, ScriptRuntime& runtime,
                                StringBuilderBase& reason) noexcept;

    // viewer(VM 관찰 문맥 — 부른 instance의 VM handle) 쪽 플레이어의 액션 값이다(c-D5). 사전 밖
    // 번호·플레이어 없음·묶인 World 없음은 0 벡터다. `InputAction.Value`가 부르고 시험도 부른다.
    Vec3d ActionValue(uint32 action, uint64 viewer) const noexcept;

private:
    const input::ActionNameDictionary* actions_ = nullptr;
    ScriptSession* session_ = nullptr;
};

} // namespace rocks
