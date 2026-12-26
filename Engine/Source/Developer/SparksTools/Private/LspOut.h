#pragma once

#include <Core/Text/Json.h>
#include <Core/Text/StringView.h>

#include "LspText.h"

// 언어 서버와 디버그 어댑터가 보내는 JSON을 이어 쓰는 도우미다.
namespace rocks::sparks::tools::detail {

// JsonWriter 호출의 결과를 버리는 감싸개다 — writer는 첫 오류를 기억하고 Finish가 돌려준다.
class LspOut final {
public:
    explicit LspOut(JsonWriter& writer) noexcept : writer_(writer) {
    }

    // 줄바꿈과 들여쓰기가 없는 출력이다.
    static JsonWriterOptions Compact() noexcept {
        JsonWriterOptions options;
        options.compact = true;
        return options;
    }

    LspOut& Object() noexcept {
        static_cast<void>(writer_.BeginObject());
        return *this;
    }

    LspOut& End() noexcept {
        static_cast<void>(writer_.EndObject());
        return *this;
    }

    LspOut& Array() noexcept {
        static_cast<void>(writer_.BeginArray());
        return *this;
    }

    LspOut& EndArray() noexcept {
        static_cast<void>(writer_.EndArray());
        return *this;
    }

    LspOut& Key(StringView key) noexcept {
        static_cast<void>(writer_.Key(key));
        return *this;
    }

    LspOut& Text(StringView value) noexcept {
        static_cast<void>(writer_.String(value));
        return *this;
    }

    LspOut& Number(int64 value) noexcept {
        static_cast<void>(writer_.Int64(value));
        return *this;
    }

    LspOut& Flag(bool value) noexcept {
        static_cast<void>(writer_.Bool(value));
        return *this;
    }

    LspOut& Null() noexcept {
        static_cast<void>(writer_.Null());
        return *this;
    }

    LspOut& Value(JsonValue value) noexcept {
        static_cast<void>(writer_.Value(value));
        return *this;
    }

    LspOut& Position(LspPosition position) noexcept {
        return Object()
            .Key("line")
            .Number(position.line)
            .Key("character")
            .Number(position.character)
            .End();
    }

private:
    JsonWriter& writer_;
};

} // namespace rocks::sparks::tools::detail
