#pragma once

#include <Base/Compiler.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>

namespace rocks::reflection_fixture {

// 세부 패널 버튼 함수(ROCKS_FUNCTION(EditorButton) — Docs/Design/ScriptRuntime/55-EI13.ko.md
// 55.4절) fixture다. 생성 코드가 TypeEditorMeta::buttons에 싣는 정보와 CallEditorButton의 호출을
// ObjectRuntime 시험(EditorButtonTests)이 본다: 표시 이름·범주·도움말·순위, `Result<void>` 실패,
// C++ 재정의, Sparks 재정의(ScriptRuntime 시험), EditorOnly 함수, 버튼이 될 수 없는 모양.
ROCKS_CLASS(ScriptExtensible)
class EditorButtonTarget : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit EditorButtonTarget(Allocator&) noexcept {
    }

    using Hook = void (*)(void* context) noexcept;

    ROCKS_PROPERTY() int32 presses = 0;
    // Clear가 도는 동안 부를 시험 hook이다(리플렉션 밖).
    ROCKS_NATIVE() Hook hook = nullptr;
    ROCKS_NATIVE() void* hookContext = nullptr;

    ROCKS_FUNCTION(EditorButton, ScriptOverridable, DisplayName = "Rebuild Preview",
                   Category = "Preview|Build", Help = "Rebuilds the preview.", DisplayPriority = 2)
    virtual void Rebuild() noexcept {
        presses += 1;
    }

    // 누른 적이 없으면 InvalidArgument다.
    ROCKS_FUNCTION(EditorButton, Category = "Preview|Build", DisplayPriority = -1)
    Result<void> Validate() noexcept {
        return presses == 0 ? Result<void>::Failure(ErrorCode::InvalidArgument)
                            : Result<void>::Success();
    }

    ROCKS_FUNCTION(EditorButton) void Clear() noexcept {
        presses = 0;
        if (hook != nullptr) {
            hook(hookContext);
        }
    }

#if ROCKS_WITH_EDITOR
    ROCKS_FUNCTION(EditorButton, EditorOnly) void Inspect() noexcept {
        presses += 100;
    }
#endif

    // 아래는 버튼이 아닌 함수다. 등록 시험이 버튼 목록에 넣어 거부를 본다.
    ROCKS_FUNCTION() void Plain() noexcept {
        presses += 1000;
    }

    ROCKS_FUNCTION() void Take(int32 value) noexcept {
        presses = value;
    }

    ROCKS_FUNCTION(Pure) int32 Total() const noexcept {
        return presses;
    }

    ROCKS_FUNCTION() static void Nothing() noexcept {
    }
};

// 물려받은 버튼을 C++로 재정의하고(표시를 다시 달지 않는다) 자기 버튼을 더하는 파생이다.
ROCKS_CLASS()
class EditorButtonChild : public EditorButtonTarget {
    ROCKS_GENERATED_BODY()

public:
    using EditorButtonTarget::EditorButtonTarget;

    void Rebuild() noexcept override {
        presses += 10;
    }

    ROCKS_FUNCTION(EditorButton, Category = "Another") void Apply() noexcept {
        presses = 7;
    }
};

} // namespace rocks::reflection_fixture
