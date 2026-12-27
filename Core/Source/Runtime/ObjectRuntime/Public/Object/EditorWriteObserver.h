#pragma once

#include <Base/Types.h>
#include <Core/Error.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 객체를 알리는 까닭이다(EditorWriteObserver).
enum class EditorWriteCertainty : uint8 {
    // 바로 뒤에 이 객체의 값을 바꾼다. 기록할 수 없으면 바꾸지 못하게 막아야 한다.
    Writes,
    // 바뀔지 모른다(구간 안의 코드가 막 빌리는 객체 — 읽기만 할 수도 있다). 함수를 막지 못한다.
    MayWrite
};

// 편집 호출 구간(EditorScriptScope) 안에서 바뀔 객체를 바뀌기 직전에 받는다(Docs/Design/
// ScriptRuntime/55-EI13.ko.md 55.4절 13b-D6). 버튼 함수는 무엇을 바꿀지 미리 알 수 없으므로,
// 편집 명령이 이것으로 객체의 앞 값을 떠 두었다가 실행 취소로 기록한다.
//
// 같은 객체를 여러 번 알릴 수 있다(처음 알림에서만 뜨면 된다). registry 소유 스레드에서 부르며,
// 부르는 코드가 다른 객체를 이미 빌리고 있을 수 있다. 안에서 객체를 읽거나 빌려도 되고, 그것은
// 다시 알리지 않는다. 객체를 바꾸거나 만들거나 스크립트를 부르지 않는다.
//
// 사용 예:
//   class CaptureFirstTouch final : public EditorWriteObserver {
//       Result<void> OnBeforeWrite(ObjectHandle object, EditorWriteCertainty) noexcept override {
//           return Known(object) ? Result<void>::Success() : Capture(object);
//       }
//   };
class ROCKS_OBJECTRUNTIME_API EditorWriteObserver {
public:
    EditorWriteObserver() noexcept = default;
    EditorWriteObserver(const EditorWriteObserver&) = delete;
    EditorWriteObserver& operator=(const EditorWriteObserver&) = delete;

    // object의 앞 값을 뜬다. 실패를 돌려주면 호출 전체가 실패로 끝난다. Writes면 그 값도 바뀌지
    // 않는다. MayWrite는 읽기만 하는 객체에도 오므로, 기록할 필요가 없는 객체에는 성공을 돌려준다.
    // 실패한 뒤에도 MayWrite는 계속 온다(전부 되돌리려면 뒤에 바뀌는 객체도 떠 두어야 한다).
    virtual Result<void> OnBeforeWrite(ObjectHandle object,
                                       EditorWriteCertainty certainty) noexcept = 0;

    // object가 구간 안에서 새로 만들어졌다(방금 공개되어 아직 아무도 빌리지 않았다). 앞 값이 없는
    // 객체이므로 뒤의 OnBeforeWrite에서 뜨지 않게 적어 둔다. World의 객체 생성은 구간에서
    // 거부되므로 오는 것은 World 밖의 객체(에셋의 하위 객체 등)다. 실패를 돌려주면 호출 전체가
    // 실패로 끝나고 객체는 그대로 남는다.
    virtual Result<void> OnCreated(ObjectHandle object) noexcept {
        (void)object;
        return Result<void>::Success();
    }

protected:
    ~EditorWriteObserver() noexcept = default;
};

} // namespace rocks
