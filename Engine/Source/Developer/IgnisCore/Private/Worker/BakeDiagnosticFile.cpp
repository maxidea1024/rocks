#include <IgnisCore/Worker/BakeDiagnosticFile.h>

#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::ignis {

namespace BakeDiagnosticFile_cpp {

constexpr usize ValueCount = 2;

void WriteField(JsonWriter& writer, StringView name, uint64 value) noexcept {
    (void)writer.Key(name);
    (void)writer.UInt64(value);
}

void WriteDiagnostic(JsonWriter& writer, const BakeRunDiagnostic& diagnostic) noexcept {
    (void)writer.BeginObject();
    WriteField(writer, "code", static_cast<uint64>(diagnostic.code));
    WriteField(writer, "severity", static_cast<uint64>(diagnostic.severity));
    if (diagnostic.allocation != NoBakeAllocation) {
        WriteField(writer, "allocation", diagnostic.allocation);
    }

    WriteField(writer, "detail", diagnostic.detail);
    (void)writer.Key("values");
    (void)writer.BeginArray();
    for (const uint64 value : diagnostic.values) {
        (void)writer.UInt64(value);
    }

    (void)writer.EndArray();
    (void)writer.EndObject();
}

// object의 name 항목이 limit 이하의 정수면 out에 두고 true다.
bool ReadField(const JsonValue& object, StringView name, uint64 limit, uint64& out) noexcept {
    const JsonValue value = object.Find(name);
    if (!value.IsValid() || !value.IsNumber()) {
        return false;
    }

    auto read = value.TryGetUInt64();
    if (!read || read.Value() > limit) {
        return false;
    }

    out = read.Value();
    return true;
}

bool ReadDiagnostic(const JsonValue& object, BakeRunDiagnostic& out) noexcept {
    constexpr uint64 AnyValue = NumericLimits<uint64>::Max();
    uint64 code = 0;
    uint64 severity = 0;
    if (!object.IsObject() || !ReadField(object, "code", IgnisDiagnosticCodeMax, code) ||
        !IsKnownIgnisDiagnosticCode(static_cast<uint16>(code)) ||
        !ReadField(object, "severity", static_cast<uint64>(IgnisDiagnosticSeverity::Error),
                   severity) ||
        !ReadField(object, "detail", AnyValue, out.detail)) {
        return false;
    }

    out.code = static_cast<IgnisDiagnosticCode>(code);
    out.severity = static_cast<IgnisDiagnosticSeverity>(severity);
    if (object.Find("allocation").IsValid()) {
        uint64 allocation = 0;
        if (!ReadField(object, "allocation", NoBakeAllocation - 1, allocation)) {
            return false;
        }

        out.allocation = static_cast<uint32>(allocation);
    }

    const JsonValue values = object.Find("values");
    if (!values.IsValid() || !values.IsArray() || values.Size() != ValueCount) {
        return false;
    }

    for (usize index = 0; index < ValueCount; ++index) {
        const JsonValue value = values.At(index);
        if (!value.IsNumber()) {
            return false;
        }

        auto read = value.TryGetUInt64();
        if (!read) {
            return false;
        }

        out.values[index] = read.Value();
    }

    return true;
}

} // namespace BakeDiagnosticFile_cpp

Result<String> WriteBakeDiagnosticFile(Span<const BakeRunDiagnostic> diagnostics,
                                       Allocator& allocator) noexcept {
    using namespace BakeDiagnosticFile_cpp;
    StringBuilder<> text(allocator);
    JsonWriter writer(text);
    (void)writer.BeginObject();
    WriteField(writer, "format", BakeDiagnosticFileFormat);
    (void)writer.Key("diagnostics");
    (void)writer.BeginArray();
    for (const BakeRunDiagnostic& diagnostic : diagnostics) {
        WriteDiagnostic(writer, diagnostic);
    }

    (void)writer.EndArray();
    (void)writer.EndObject();
    // 앞 호출의 첫 오류를 Finish가 돌려준다.
    if (auto finished = writer.Finish(); !finished) {
        return Result<String>::Failure(finished.Error());
    }

    return text.TryToString(allocator);
}

Result<Array<BakeRunDiagnostic>> ReadBakeDiagnosticFile(StringView text,
                                                        Allocator& allocator) noexcept {
    using namespace BakeDiagnosticFile_cpp;
    using Out = Array<BakeRunDiagnostic>;
    JsonDocument document(allocator);
    if (const JsonError parsed = document.Parse(text); !parsed.Succeeded()) {
        return Result<Out>::Failure(parsed.code == JsonErrorCode::OutOfMemory
                                        ? ErrorCode::OutOfMemory
                                        : ErrorCode::CorruptData);
    }

    const JsonValue root = document.Root();
    uint64 format = 0;
    if (!root.IsObject() || !ReadField(root, "format", NumericLimits<uint64>::Max(), format)) {
        return Result<Out>::Failure(ErrorCode::CorruptData);
    }

    if (format != BakeDiagnosticFileFormat) {
        return Result<Out>::Failure(ErrorCode::Unsupported);
    }

    const JsonValue list = root.Find("diagnostics");
    if (!list.IsValid() || !list.IsArray()) {
        return Result<Out>::Failure(ErrorCode::CorruptData);
    }

    Out out(allocator);
    if (!out.TryReserve(list.Size())) {
        return Result<Out>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < list.Size(); ++index) {
        BakeRunDiagnostic diagnostic;
        if (!ReadDiagnostic(list.At(index), diagnostic)) {
            return Result<Out>::Failure(ErrorCode::CorruptData);
        }

        if (!out.TryPushBack(diagnostic)) {
            return Result<Out>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<Out>::Success(static_cast<Out&&>(out));
}

} // namespace rocks::ignis
