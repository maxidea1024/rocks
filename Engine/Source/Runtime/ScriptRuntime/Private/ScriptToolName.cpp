#include <ScriptRuntime/ScriptToolName.h>

namespace rocks {

void AppendScriptToolName(StringBuilderBase& out, StringView path, StringView className) noexcept {
    constexpr StringView Extension = ".spark";
    if (path.EndsWith(Extension)) {
        path = StringView(path.Data(), path.ByteCount() - Extension.ByteCount());
    }

    bool start = true;
    const auto put = [&](char c) noexcept {
        const bool letter = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
        const bool digit = c >= '0' && c <= '9';
        if (c == '.') {
            if (!start) {
                out.Append(".");
                start = true;
            }

            return;
        }

        if (start && digit) {
            out.Append("_");
        }

        out.Append(StringView(letter || digit ? &c : "_", 1));
        start = false;
    };
    for (usize at = 0; at < path.ByteCount(); ++at) {
        const char c = path.Data()[at];
        put(c == '/' || c == '\\' ? '.' : c);
    }

    put('.');
    for (usize at = 0; at < className.ByteCount(); ++at) {
        put(className.Data()[at]);
    }
}

} // namespace rocks
