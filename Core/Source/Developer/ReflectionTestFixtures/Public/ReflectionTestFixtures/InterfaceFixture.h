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

// 리플렉션 함수를 가진 interface다(IF1c): 순수 가상·기본 본문 Pure const·Result 반환.
ROCKS_INTERFACE(ScriptType)
class IFixtureScored {
    ROCKS_GENERATED_BODY()

public:
    ROCKS_FUNCTION(ScriptCallable) virtual int32 Score(int32 bonus) noexcept = 0;

    ROCKS_FUNCTION(Pure, ScriptCallable) virtual int32 Peek() const noexcept {
        return -1;
    }

    ROCKS_FUNCTION(ScriptCallable) virtual Result<int32> Spend(int32 amount) noexcept = 0;

protected:
    ~IFixtureScored() = default;
};

// base interface의 slot 뒤에 자기 함수를 더한다.
ROCKS_INTERFACE(ScriptType)
class IFixtureRanked : public IFixtureScored {
    ROCKS_GENERATED_BODY()

public:
    ROCKS_FUNCTION(Pure, ScriptCallable) virtual int32 Rank() const noexcept = 0;

protected:
    ~IFixtureRanked() = default;
};

// interface 함수를 구현한다: Score는 리플렉션 override(이름 조회가 클래스 함수를 먼저 잡는다),
// Spend·Rank는 리플렉션하지 않은 override, Peek은 interface 기본 본문이다.
ROCKS_CLASS()
class ScoreKeeper : public Object, public IFixtureRanked {
    ROCKS_GENERATED_BODY()

public:
    ROCKS_PROPERTY() int32 score = 0;

    ROCKS_FUNCTION() int32 Score(int32 bonus) noexcept override {
        score += bonus;
        return score;
    }

    Result<int32> Spend(int32 amount) noexcept override {
        if (amount > score) {
            return Result<int32>::Failure(ErrorCode::Overflow);
        }

        score -= amount;
        return Result<int32>::Success(score);
    }

    int32 Rank() const noexcept override {
        return 1;
    }
};

// base 클래스의 구현 표를 물려받고 Rank를 다시 구현하며 Spend override를 리플렉션한다(slot은 그대로
// interface 함수 ID — 앞부분 규칙).
ROCKS_CLASS()
class ScoreKeeperChild : public ScoreKeeper {
    ROCKS_GENERATED_BODY()

public:
    ROCKS_FUNCTION() Result<int32> Spend(int32 amount) noexcept override {
        score -= amount * 2;
        return Result<int32>::Success(score);
    }

    int32 Rank() const noexcept override {
        return 99;
    }
};

// 반환 없는 함수를 가진 interface다(Sparks 구현 호출 — ScriptRuntime 45장 33.11: Sparks 클래스가
// 구현하면 interface 호출이 생성 thunk의 Sparks 분기로 간다, 33.4절 순수 가상 열의 void 행).
ROCKS_INTERFACE(ScriptType)
class IFixtureSignaled {
    ROCKS_GENERATED_BODY()

public:
    ROCKS_FUNCTION(ScriptCallable) virtual void Signal(int32 value) noexcept = 0;

protected:
    ~IFixtureSignaled() = default;
};

// IFixtureScored를 C++로 구현한 확장 클래스다(ScriptRuntime 45장 33.11 — Sparks 파생이
// IFixtureRanked를 더하면 조상 IFixtureScored 호출은 이 C++ 구현이, Rank는 Sparks 구현이 받는다).
ROCKS_CLASS(ScriptExtensible)
class ScriptScoreHolder : public Object, public IFixtureScored {
    ROCKS_GENERATED_BODY()

public:
    int32 Score(int32 bonus) noexcept override {
        score += bonus;
        return score;
    }

    Result<int32> Spend(int32 amount) noexcept override {
        score -= amount;
        return Result<int32>::Success(score);
    }

    ROCKS_PROPERTY() int32 score = 0;
};

// interface를 구현하지 않는다(ObjectCast가 Success(nullptr)).
ROCKS_CLASS()
class InterfaceFree : public Object {
    ROCKS_GENERATED_BODY()

public:
    ROCKS_PROPERTY() int32 value = 0;
};

} // namespace rocks::reflection_fixture
