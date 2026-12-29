#include <EditorBackend/ProjectBuild/SparksProgramFile.h>

namespace rocks::editor {
namespace {

constexpr unsigned char AsciiLimit = 0x80;

bool IsAscii(StringView text) noexcept {
    for (usize at = 0; at < text.ByteCount(); ++at) {
        if (static_cast<unsigned char>(text.Data()[at]) >= AsciiLimit) {
            return false;
        }
    }

    return true;
}

// text를 ASCII 소문자로 out에 붙인다(C# ToLowerInvariant와 ASCII에서 같다).
void AppendLower(StringBuilderBase& out, StringView text) noexcept {
    for (usize at = 0; at < text.ByteCount(); ++at) {
        const char value = text.Data()[at];
        const char lower =
            value >= 'A' && value <= 'Z' ? static_cast<char>(value - 'A' + 'a') : value;
        out.Append(StringView(&lower, 1));
    }
}

} // namespace

Result<void> EditorTargetOutputFolder(StringView projectDirectory, StringView projectName,
                                      StringView configuration, StringBuilderBase& out) noexcept {
    out.Clear();
    if (projectDirectory.IsEmpty() || projectName.IsEmpty() || configuration.IsEmpty() ||
        !IsAscii(projectName) || !IsAscii(configuration)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    usize directoryBytes = projectDirectory.ByteCount();
    while (directoryBytes > 1 && (projectDirectory.Data()[directoryBytes - 1] == '/' ||
                                  projectDirectory.Data()[directoryBytes - 1] == '\\')) {
        --directoryBytes;
    }

    out.Append(StringView(projectDirectory.Data(), directoryBytes));
    out.Append("/out/");
    out.Append(SparksHostPlatformName);
    out.Append("-");
    AppendLower(out, projectName);
    AppendLower(out, EditorTargetSuffix);
    out.Append("-");
    AppendLower(out, configuration);
    if (out.HasFailed()) {
        out.Clear();
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

Result<void> SparksProgramFile(StringView projectDirectory, StringView projectName,
                               StringView configuration, StringBuilderBase& out) noexcept {
    if (auto made = EditorTargetOutputFolder(projectDirectory, projectName, configuration, out);
        !made) {
        return made;
    }

    out.Append("/");
    out.Append(SparksProgramListPath);
    if (out.HasFailed()) {
        out.Clear();
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
