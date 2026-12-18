#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>

// Sparks 재정의 가능 함수(ROCKS_FUNCTION(ScriptOverridable) — Docs/Design/ScriptRuntime/
// 40-EI10-Plan.ko.md 33.6절 a-D7) fixture다. 메타 컴파일러가 클래스마다 대리 클래스
// ScriptProxy<T>를 만들고, ObjectRuntime 시험이 그 construct·destroy로 가짜 스크립트 타입을 등록해
// 재정의 있음·없음·실패 원인과 기반 호출(FunctionCall::InvokeBase)을 본다.

namespace rocks::reflection_fixture {

// 재정의 가능 override의 dispatch 키가 interface 함수 ID인 경우(IR-D14 — 40장 a-D1)를 보는
// interface다.
ROCKS_INTERFACE(ScriptType)
class IScriptOverrideProbe {
    ROCKS_GENERATED_BODY()

public:
    ROCKS_FUNCTION(ScriptCallable) virtual int32 Probe(int32 value) noexcept = 0;

protected:
    ~IScriptOverrideProbe() = default;
};

// 본문 있는 재정의 가능 함수를 모양별로 가진 확장 클래스다. C++ 구현은 calls를 올리고 받은 값을
// 남긴다(시험이 C++ 구현이 돌았는지 본다). Reset은 private 가상 함수, Probe는 interface 함수의
// 재정의 가능 override(C++ 구현은 값의 세 배)다.
ROCKS_CLASS(ScriptExtensible)
class ScriptOverrideBase : public Object, public IScriptOverrideProbe {
    ROCKS_GENERATED_BODY()

public:
    explicit ScriptOverrideBase(Allocator& allocator) noexcept : lastText(allocator) {
    }

    ROCKS_PROPERTY() int32 calls = 0;
    ROCKS_PROPERTY() int32 lastValue = 0;
    ROCKS_PROPERTY() String lastText;

    ROCKS_FUNCTION(ScriptOverridable) virtual void Ping(int32 value) noexcept {
        ++calls;
        lastValue = value;
    }

    ROCKS_FUNCTION(ScriptOverridable) virtual int32 Score(int32 start) noexcept {
        ++calls;
        return start + 1;
    }

    ROCKS_FUNCTION(ScriptOverridable) virtual Result<bool> Check(int32 value) noexcept {
        ++calls;
        if (value < 0) {
            return Result<bool>::Failure(ErrorCode::InvalidArgument);
        }

        return Result<bool>::Success(value > 0);
    }

    ROCKS_FUNCTION(ScriptOverridable) virtual int32 Peek() const noexcept {
        return lastValue;
    }

    ROCKS_FUNCTION(ScriptOverridable) virtual int32 Measure(StringView text) noexcept {
        ++calls;
        return static_cast<int32>(text.ByteCount());
    }

    ROCKS_FUNCTION(ScriptOverridable) virtual int32 Sum(const Array<int32>& values) noexcept {
        ++calls;
        int32 total = 0;
        for (const int32 value : values) {
            total += value;
        }

        return total;
    }

    ROCKS_FUNCTION(ScriptOverridable) int32 Probe(int32 value) noexcept override {
        ++calls;
        lastValue = value;
        return value * 3;
    }

    // C++에서 Reset을 부르는 공개 진입점이다(가상 호출 — 대리면 재정의 판정을 지난다).
    void CallReset() noexcept {
        Reset();
    }

private:
    ROCKS_FUNCTION(ScriptOverridable) virtual void Reset() noexcept {
        ++calls;
        lastValue = 0;
    }
};

// 순수 가상 재정의 가능 함수만 가진 추상 확장 클래스다. 생성자는 protected다(대리가 부른다).
ROCKS_CLASS(Abstract, ScriptExtensible)
class ScriptOverrideAbstract : public Object {
    ROCKS_GENERATED_BODY()

public:
    ROCKS_FUNCTION(ScriptOverridable) virtual void Signal(int32 value) noexcept = 0;
    ROCKS_FUNCTION(ScriptOverridable) virtual Result<int32> Evaluate(int32 value) noexcept = 0;

protected:
    ScriptOverrideAbstract() noexcept = default;
};

// ScriptOverrideBase를 상속해 Ping을 리플렉션 없이 다시 구현한 클래스다(기반 호출은 가장 가까운
// C++ 구현 — calls를 10 올리고 값을 두 배로 남긴다).
ROCKS_CLASS()
class ScriptOverrideDerived : public ScriptOverrideBase {
    ROCKS_GENERATED_BODY()

public:
    using ScriptOverrideBase::ScriptOverrideBase;

    void Ping(int32 value) noexcept override {
        calls += 10;
        lastValue = value * 2;
    }
};

// 노출 표지가 없는 interface 함수를 구현 클래스가 재정의 가능 override(IR-D14 — 노출 포함)로 내는
// 경우다(ScriptRuntime 41장 33.8.7). Sparks 호출은 interface 함수 ID로 묶이고 host는 클래스
// override의 표지로 노출을 본다.
ROCKS_INTERFACE()
class IScriptOverrideQuiet {
    ROCKS_GENERATED_BODY()

public:
    ROCKS_FUNCTION() virtual int32 Whisper(int32 value) noexcept = 0;

protected:
    ~IScriptOverrideQuiet() = default;
};

ROCKS_CLASS(ScriptExtensible)
class ScriptOverrideQuiet : public Object, public IScriptOverrideQuiet {
    ROCKS_GENERATED_BODY()

public:
    ROCKS_FUNCTION(ScriptOverridable) int32 Whisper(int32 value) noexcept override {
        return value + 1;
    }
};

// interface 함수를 C++로만 구현하고 리플렉션하지 않은 클래스다(ScriptRuntime 44장 33.10.2 d-D3 —
// IR-D14 재정의는 구현 클래스의 리플렉션 override가 있어야 하므로 등록이 거부한다).
ROCKS_CLASS(ScriptExtensible)
class ScriptOverrideMute : public Object, public IScriptOverrideQuiet {
    ROCKS_GENERATED_BODY()

public:
    int32 Whisper(int32 value) noexcept override {
        return value;
    }
};

// Sparks 재정의 변환이 없는 결과 모양이다(ScriptRuntime 44장 33.10.2 d-D3 (d)): Array 결과를
// 재정의한 Sparks class는 등록이 Unsupported로 거부한다(객체 참조를 담은 struct 결과는 리플렉션이
// RMC2704로 막는다).
ROCKS_CLASS(ScriptExtensible)
class ScriptOverrideShapes : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit ScriptOverrideShapes(Allocator& allocator) noexcept : allocator_(&allocator) {
    }

    ROCKS_FUNCTION(ScriptOverridable) virtual Array<int32> List() noexcept {
        return Array<int32>(*allocator_);
    }

private:
    ROCKS_NATIVE() Allocator* allocator_;
};

} // namespace rocks::reflection_fixture
