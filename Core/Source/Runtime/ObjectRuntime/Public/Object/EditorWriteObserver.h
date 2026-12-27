#pragma once

#include <Base/Types.h>
#include <Core/Error.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 객체를 알리는 까닭이다(EditorWriteObserver).
enum class EditorWriteCertainty : uint8 {
    // 바로 뒤에 이 객체의 값을 바꾼다. 기록할 수 없으면 바꾸지 못하게 막아야 한다.
    Writes,
    // 바꿀지 모른다(스크립트가 부른 엔진 함수에 인자로 넘긴 객체). 기록할 수 없어도 함수는 돈다.
    MayWrite
};

// 편집 호출 구간(EditorScriptScope) 안에서 바뀔 객체를 바뀌기 직전에 받는다(Docs/Design/
// ScriptRuntime/55-EI13.ko.md 55.4절 13b-D6). 버튼 함수는 무엇을 바꿀지 미리 알 수 없으므로,
// 편집 명령이 이것으로 객체의 앞 값을 떠 두었다가 실행 취소로 기록한다.
//
// 같은 객체를 여러 번 알릴 수 있다(처음 알림에서만 뜨면 된다). registry 소유 스레드에서, 객체를
// 빌리지 않은 채 부른다. 안에서 객체를 바꾸거나 스크립트를 부르지 않는다.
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

    // object의 앞 값을 뜬다. Writes에서 실패를 돌려주면 그 값은 바뀌지 않고 호출 전체가 실패한다.
    // MayWrite의 실패는 버린다.
    virtual Result<void> OnBeforeWrite(ObjectHandle object,
                                       EditorWriteCertainty certainty) noexcept = 0;

protected:
    ~EditorWriteObserver() noexcept = default;
};

} // namespace rocks
