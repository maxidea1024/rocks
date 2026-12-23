#include <NodeGraph/UniqueNodeName.h>

namespace rocks::nodegraph {

bool IsNodeNameTaken(Span<const String> names, StringView name) noexcept {
    for (const String& existing : names) {
        if (EqualsIgnoringAsciiCase(existing.View(), name)) {
            return true;
        }
    }

    return false;
}

Result<void> MakeUniqueNodeName(Span<const String> names, StringView base,
                                StringBuilder<>& out) noexcept {
    out.Clear();
    if (auto copied = out.TryAppend(base); !copied) {
        return copied;
    }

    // 이름 N개면 N + 1번 안에 끝난다.
    for (uint32 suffix = 1; IsNodeNameTaken(names, out.View()); ++suffix) {
        out.Clear();
        if (auto formatted = out.TryAppendFormat("{}_{}", base, suffix); !formatted) {
            return formatted;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::nodegraph
