#include <Projects/ProjectDescriptor.h>

#include "ProjectsAllocator.h"

#include <Core/FileRead.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Fatal.h>
#include <Platform/File.h>

namespace rocks {

namespace {

// 기술자 JSON 깊이 한도다(C# Descriptors.Parse MaxDepth와 같다).
constexpr uint32 MaxDescriptorDepth = 16;

// 모듈 이름 규칙이다(C 식별자 — 영문자·숫자·'_', 숫자로 시작하지 않음).
bool IsIdentifier(StringView name) noexcept {
    if (name.IsEmpty()) {
        return false;
    }

    for (usize index = 0; index < name.ByteCount(); ++index) {
        const char value = name.Data()[index];
        const bool letter = (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z');
        const bool digit = value >= '0' && value <= '9';
        if (!letter && value != '_' && !(digit && index != 0)) {
            return false;
        }
    }

    return true;
}

// 대소문자를 무시한 ASCII 비교다(C# 모듈 이름 중복 검사 StringComparer.OrdinalIgnoreCase와
// 같다 — 이름은 ASCII 식별자다).
bool SameIgnoringCase(StringView left, StringView right) noexcept {
    if (left.ByteCount() != right.ByteCount()) {
        return false;
    }

    for (usize index = 0; index < left.ByteCount(); ++index) {
        char a = left.Data()[index];
        char b = right.Data()[index];
        a = a >= 'A' && a <= 'Z' ? static_cast<char>(a - 'A' + 'a') : a;
        b = b >= 'A' && b <= 'Z' ? static_cast<char>(b - 'A' + 'a') : b;
        if (a != b) {
            return false;
        }
    }

    return true;
}

} // namespace

ProjectDescriptor::ProjectDescriptor() noexcept
    : text_(detail::ProjectsAllocator()), names_(detail::ProjectsAllocator()) {
}

ProjectDescriptor::~ProjectDescriptor() noexcept = default;

void ProjectDescriptor::Clear() noexcept {
    text_.Clear();
    names_.Clear();
    error_[0] = '\0';
}

StringView ProjectDescriptor::ModuleName(usize index) const noexcept {
    if (index >= names_.Size()) {
        platform::Fatal("ProjectDescriptor::ModuleName index out of range");
    }

    return StringView(text_.Data() + names_[index]);
}

StringView ProjectDescriptor::ErrorText() const noexcept {
    return StringView(error_);
}

Result<void> ProjectDescriptor::TryRead(StringView path) noexcept {
    Clear();
    // 실패 이유를 error_에 쓰고(넘치면 자른다) 내용을 비운 채 code를 돌려준다.
    auto fail = [&](ErrorCode code, StringView format, const auto&... args) noexcept {
        text_.Clear();
        names_.Clear();
        FixedStringBuilder message{Span<char>(error_, ErrorTextBytes - 1)};
        (void)message.TryAppendFormat(format, args...);
        error_[message.ByteCount()] = '\0';
        return Result<void>::Failure(code);
    };

    Allocator& allocator = detail::ProjectsAllocator();
    Array<uint8> bytes(allocator);
    bool existed = false;
    if (auto read = ReadWholeFile(platform::PhysicalFileSystem(), path, MaxDescriptorBytes, bytes,
                                  existed);
        !read) {
        if (read.Error() == ErrorCode::CapacityExceeded) {
            return fail(read.Error(), "Project descriptor {} is larger than {} bytes", path,
                        MaxDescriptorBytes);
        }

        return fail(read.Error(), "Project descriptor {} cannot be read ({})", path,
                    StringView(ErrorCodeName(read.Error())));
    }

    if (!existed) {
        return fail(ErrorCode::NotFound, "Project descriptor {} does not exist", path);
    }

    JsonDocument document(allocator);
    JsonReadOptions options;
    options.maxInputBytes = MaxDescriptorBytes;
    options.maxDepth = MaxDescriptorDepth;
    const JsonError parsed = document.Parse(
        StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()), options);
    if (!parsed.Succeeded()) {
        if (parsed.code == JsonErrorCode::OutOfMemory) {
            return fail(ErrorCode::OutOfMemory, "Out of memory while reading project descriptor {}",
                        path);
        }

        return fail(ErrorCode::CorruptData, "Project descriptor {} is not valid JSON at {}:{}: {}",
                    path, parsed.position.line, parsed.position.column,
                    StringView(JsonErrorMessage(parsed.code)));
    }

    const JsonValue root = document.Root();
    if (!root.IsObject()) {
        return fail(ErrorCode::CorruptData, "Project descriptor {} root must be a JSON object",
                    path);
    }

    const JsonValue modules = root.Find("modules");
    if (!modules.IsValid()) {
        return Result<void>::Success();
    }

    if (!modules.IsArray()) {
        return fail(ErrorCode::CorruptData, "Project descriptor {} modules must be an array", path);
    }

    usize textBytes = 0;
    for (usize index = 0; index < modules.Size(); ++index) {
        const JsonValue module = modules.At(index);
        const JsonValue name = module.IsObject() ? module.Find("name") : JsonValue();
        if (!name.IsString() || !IsIdentifier(name.GetString())) {
            return fail(ErrorCode::CorruptData,
                        "Project descriptor {} modules[{}] must be an object whose name is a C "
                        "identifier",
                        path, index);
        }

        for (usize earlier = 0; earlier < index; ++earlier) {
            if (SameIgnoringCase(modules.At(earlier).Find("name").GetString(), name.GetString())) {
                return fail(ErrorCode::CorruptData, "Project descriptor {} lists module {} twice",
                            path, name.GetString());
            }
        }

        textBytes += name.GetString().ByteCount() + 1;
    }

    if (!text_.TryReserve(textBytes) || !names_.TryReserve(modules.Size())) {
        return fail(ErrorCode::OutOfMemory, "Out of memory while reading project descriptor {}",
                    path);
    }

    for (usize index = 0; index < modules.Size(); ++index) {
        const StringView name = modules.At(index).Find("name").GetString();
        if (!names_.TryPushBack(text_.Size())) {
            platform::Fatal("ProjectDescriptor reserved name push failed");
        }

        for (usize byte = 0; byte < name.ByteCount(); ++byte) {
            if (!text_.TryPushBack(name.Data()[byte])) {
                platform::Fatal("ProjectDescriptor reserved text push failed");
            }
        }

        if (!text_.TryPushBack('\0')) {
            platform::Fatal("ProjectDescriptor reserved text push failed");
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
