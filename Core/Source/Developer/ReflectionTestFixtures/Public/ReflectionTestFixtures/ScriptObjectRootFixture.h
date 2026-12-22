#pragma once

#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectHandle.h>

// Sparks 루트 객체 타입 `Object`(Docs/Design/ScriptRuntime/49-ObjectRoot.ko.md 36.3절) fixture다.
// 대상이 rocks::Object인 ObjectHandle 인자가 Sparks에 `Object?`로 보이는지를, 스크립트가 부르는 엔진
// 함수(Show)와 스크립트가 구현하는 interface 함수(Take — UI 목록 엔트리의 항목 통지와 같은 모양)로
// 본다.

namespace rocks::reflection_fixture {

// 아무 객체나 항목으로 받는 interface다(UE IUserObjectListEntry::NativeOnListItemObjectSet과 같은
// 모양). Sparks class가 구현하고 C++가 리플렉션 함수 호출로 부른다.
ROCKS_INTERFACE(ScriptType)
class IFixtureItemTaker {
    ROCKS_GENERATED_BODY()

public:
    // item을 받는다(null이면 항목이 없다).
    ROCKS_FUNCTION(ScriptCallable) virtual void Take(ObjectHandle item) noexcept = 0;

protected:
    ~IFixtureItemTaker() = default;
};

// 스크립트가 아무 객체를 넘기는 엔진 함수를 가진 확장 클래스다.
ROCKS_CLASS(ScriptExtensible)
class ScriptItemShelf : public Object {
    ROCKS_GENERATED_BODY()

public:
    // item을 마지막으로 보인 항목으로 기록한다(null이면 비운다).
    ROCKS_FUNCTION(ScriptCallable) void Show(ObjectHandle item) noexcept {
        shown_ = item;
        ++shows_;
    }

    // 마지막으로 보인 항목이다(시험이 C++에서 읽는다).
    ObjectHandle Shown() const noexcept {
        return shown_;
    }

    // Show가 불린 수다.
    int32 Shows() const noexcept {
        return shows_;
    }

private:
    ROCKS_NATIVE() ObjectHandle shown_;
    ROCKS_NATIVE() int32 shows_ = 0;
};

} // namespace rocks::reflection_fixture
