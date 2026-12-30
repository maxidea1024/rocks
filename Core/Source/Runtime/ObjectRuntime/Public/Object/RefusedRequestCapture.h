#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

// 객체 요청을 받는 쪽(World 등)이 요청 때 거부한 요청의 알림 창이다(ScriptRuntime 42장 34.3절
// ls3-D2). 위치를 아는 호출자(Sparks host의 엔진 함수 호출)가 창을 열면, World는 거부를 자기 로그
// 대신 이 창에 적고 호출자가 위치를 붙여 알린다. 창이 없으면 World가 지금처럼 스스로 알린다(C++
// 호출자). 오류 값은 창과 관계없이 그대로 돌려준다 — 창은 알림 경로만 바꾼다.
//
// 지금 거부를 적는 곳: World의 레벨 스크립트 파괴 거부(LevelScriptDestroyRejected — LevelScript
// 4.4절 LD16). `World::DestroyActor`·`Actor::RequestDestroy`, 구조 편집 지우기, 수명 만료·KillZ 같은
// 내부 파괴 요청이 모두 이 거부를 지난다.
//
// 창은 스레드별이고 겹쳐 열 수 있다(안쪽 창이 닫히면 바깥 창이 다시 현재다 — 연 순서의 반대로
// 닫아야 한다, 스택 객체로만 쓴다). 첫 거부만 적고 뒤의 거부는 수만 센다.
//
// 사용 예:
//   RefusedRequestCapture capture;
//   actor.RequestDestroy();
//   if (capture.Refused()) { Report(capture.Target(), capture.Code()); }
namespace rocks {

class ROCKS_OBJECTRUNTIME_API RefusedRequestCapture final {
public:
    RefusedRequestCapture() noexcept;
    ~RefusedRequestCapture();

    RefusedRequestCapture(const RefusedRequestCapture&) = delete;
    RefusedRequestCapture& operator=(const RefusedRequestCapture&) = delete;

    // 이 스레드에서 지금 열린 창이다(없으면 null).
    static RefusedRequestCapture* Current() noexcept;

    // 거부 하나를 적는다(code는 진단 이름 — 정적 문자열이어야 한다). 첫 거부의 대상·code만 남는다.
    void Note(ObjectHandle target, StringView code) noexcept;

    bool Refused() const noexcept {
        return count_ != 0;
    }

    // 첫 거부의 대상이다(없으면 null handle).
    ObjectHandle Target() const noexcept {
        return target_;
    }

    // 첫 거부의 진단 이름이다(없으면 빈 문자열).
    StringView Code() const noexcept {
        return code_;
    }

    uint32 Count() const noexcept {
        return count_;
    }

private:
    RefusedRequestCapture* previous_ = nullptr;
    ObjectHandle target_{};
    StringView code_;
    uint32 count_ = 0;
};

} // namespace rocks
