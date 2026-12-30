#pragma once

#include <Core/Error.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>

namespace rocks::reflection_fixture {

// Sparks `Text` 경계 fixture다(Docs/Design/ScriptRuntime/19-EI5b.ko.md b-D9 — 엔진 Text 필드
// GETF·SETF, native Text 인자·반환). caption은 스크립트가 읽고 쓰는 필드, shown은 Show가 받은
// 마지막 인자, shows는 Show를 부른 횟수다.
ROCKS_CLASS(ScriptType)
class CaptionTarget : public Object {
    ROCKS_GENERATED_BODY()

public:
    ROCKS_PROPERTY(ScriptWritable) Text caption;
    ROCKS_PROPERTY() Text shown;
    ROCKS_PROPERTY() int32 shows = 0;

    // value를 shown에 둔다(빈 Text도 값이다).
    ROCKS_FUNCTION(ScriptCallable) void Show(const Text& value) noexcept {
        shown = value.Clone();
        ++shows;
    }

    // Show가 받은 마지막 값이다.
    ROCKS_FUNCTION(Pure, ScriptCallable) Text Shown() const noexcept {
        return shown.Clone();
    }

    // which가 0이면 caption, 양수면 shown이다. 음수면 NotFound다.
    ROCKS_FUNCTION(Pure, ScriptCallable) Result<Text> Pick(int32 which) const noexcept {
        if (which < 0) {
            return Result<Text>::Failure(ErrorCode::NotFound);
        }

        return Result<Text>::Success(which == 0 ? caption.Clone() : shown.Clone());
    }
};

} // namespace rocks::reflection_fixture
