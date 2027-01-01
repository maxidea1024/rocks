#pragma once

#include <Core/Text/Json.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <EditorBackend/Documents/EditDocument.h>

namespace rocks::editor {

// 에이전트 명령이 도는 동안만 문서가 Remote 명령을 받게 한다.
class RemoteEditScope final {
public:
    explicit RemoteEditScope(EditDocument& document) noexcept
        : document_(document), before_(document.AcceptsRemote()) {
        document_.SetAcceptsRemote(true);
    }

    ~RemoteEditScope() {
        document_.SetAcceptsRemote(before_);
    }

    RemoteEditScope(const RemoteEditScope&) = delete;
    RemoteEditScope& operator=(const RemoteEditScope&) = delete;

private:
    EditDocument& document_;
    bool before_;
};

inline CommandHeader RemoteHeader(const EditDocument& document) noexcept {
    CommandHeader header;
    header.document = document.Id();
    header.origin = CommandOrigin::Remote;
    return header;
}

// 도구의 참과 거짓 인자다. 없거나 다른 형이면 거짓이다.
inline bool AgentFlagArgument(JsonValue arguments, StringView key) noexcept {
    const JsonValue value = arguments.IsValid() ? arguments.Find(key) : JsonValue();
    return value.IsBool() && value.GetBool();
}

} // namespace rocks::editor
