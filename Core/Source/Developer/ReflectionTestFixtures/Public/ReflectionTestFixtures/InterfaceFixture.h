#pragma once

#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>

// interface 구현 표 시험 대상이다(Docs/Design/InterfaceReflection.ko.md IF1b — IR-D4·IR-D6): 다형
// interface 둘(상속 사슬)과 표지 interface, 그것을 구현해 Object가 저장소 0 위치가 아닌 클래스,
// base 클래스의 표를 물려받고 interface를 더하는 파생, 표지 interface만 구현한 비다형 클래스,
// interface를 구현하지 않는 클래스다. 생성 offset이 static_cast 주소와 같은지와 ObjectCast를
// 본다(InterfaceCastTests).
namespace rocks::reflection_fixture {

ROCKS_INTERFACE(NativeOnly)
class IFixtureUsable {
    ROCKS_GENERATED_BODY()

public:
    virtual int32 Use() noexcept = 0;

protected:
    ~IFixtureUsable() = default;
};

ROCKS_INTERFACE(NativeOnly)
class IFixtureReusable : public IFixtureUsable {
    ROCKS_GENERATED_BODY()

public:
    virtual int32 Reuse() noexcept = 0;

protected:
    ~IFixtureReusable() = default;
};

ROCKS_INTERFACE()
struct IFixtureMarked {
    ROCKS_GENERATED_BODY()
};

ROCKS_INTERFACE(NativeOnly)
class IFixtureCounted {
    ROCKS_GENERATED_BODY()

public:
    virtual int32 Count() const noexcept = 0;

protected:
    ~IFixtureCounted() = default;
};

// 다형 interface를 구현한다(vptr을 가진 base가 Object보다 앞에 놓인다 — 음수 offset).
ROCKS_CLASS()
class InterfaceUser : public Object, public IFixtureReusable, public IFixtureMarked {
    ROCKS_GENERATED_BODY()

public:
    ROCKS_PROPERTY() int32 uses = 0;

    int32 Use() noexcept override {
        return ++uses;
    }

    int32 Reuse() noexcept override {
        uses += 10;
        return uses;
    }
};

// base 클래스의 구현 표를 앞부분으로 물려받고 interface 하나를 더한다.
ROCKS_CLASS()
class InterfaceUserChild : public InterfaceUser, public IFixtureCounted {
    ROCKS_GENERATED_BODY()

public:
    int32 Count() const noexcept override {
        return uses;
    }
};

// 표지 interface만 구현한 비다형 클래스다(offset 0 이상 — 빈 base 배치는 ABI가 정한다).
ROCKS_CLASS()
class MarkedOnly : public Object, public IFixtureMarked {
    ROCKS_GENERATED_BODY()

public:
    ROCKS_PROPERTY() int32 value = 0;
};

// interface를 구현하지 않는다(ObjectCast가 Success(nullptr)).
ROCKS_CLASS()
class InterfaceFree : public Object {
    ROCKS_GENERATED_BODY()

public:
    ROCKS_PROPERTY() int32 value = 0;
};

} // namespace rocks::reflection_fixture
