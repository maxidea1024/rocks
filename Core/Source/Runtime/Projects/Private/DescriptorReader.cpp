#include "DescriptorReader.h"

#include "ProjectsAllocator.h"

#include <Base/NumericLimits.h>
#include <Core/FileRead.h>
#include <Platform/File.h>
#include <Projects/DescriptorValues.h>

namespace rocks::detail {

namespace {

// 기술자 JSON 깊이 한도다(C# Descriptors.Parse MaxDepth와 같다).
constexpr uint32 MaxDescriptorDepth = 16;
// 기술자 이름 최대 길이다(C# 식별자 규칙 {0,63} + 첫 글자).
constexpr usize MaxDescriptorIdentifierBytes = 64;
// 오류 문장 안 값 목록·대상 문구 칸 크기다.
constexpr usize ListTextBytes = 256;
constexpr usize WhatTextBytes = 192;
// 32비트 정수 범위다(C# TryGetInt32).
constexpr int64 MinInt32 = NumericLimits<int32>::Min();
constexpr int64 MaxInt32 = NumericLimits<int32>::Max();

constexpr StringView ModuleKeys[] = {"name", "type", "loadingPhase", "platforms",
                                     "requiresEditorData"};
constexpr StringView ReferenceKeys[] = {"name", "enabled", "targets", "platforms",
                                        "configurations"};
constexpr StringView DependencyKeys[] = {"name", "enabled"};

bool IsAsciiLetter(char value) noexcept {
    return (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z');
}

bool IsAsciiDigit(char value) noexcept {
    return value >= '0' && value <= '9';
}

bool IsSeparator(char value) noexcept {
    return value == '/' || value == '\\';
}

// C# char.IsWhiteSpace가 참인 code point다.
bool IsWhiteSpaceCodePoint(uint32 code) noexcept {
    return (code >= 0x09 && code <= 0x0D) || code == 0x20 || code == 0x85 || code == 0xA0 ||
           code == 0x1680 || (code >= 0x2000 && code <= 0x200A) || code == 0x2028 ||
           code == 0x2029 || code == 0x202F || code == 0x205F || code == 0x3000;
}

// names에서 text(대소문자 구분)의 index다(없으면 IndexNone).
usize FindName(Span<const StringView> names, StringView text) noexcept {
    for (usize index = 0; index < names.Size(); ++index) {
        if (names[index] == text) {
            return index;
        }
    }

    return IndexNone;
}

} // namespace

bool IsDescriptorIdentifier(StringView name) noexcept {
    if (name.IsEmpty() || name.ByteCount() > MaxDescriptorIdentifierBytes ||
        !IsAsciiLetter(name.Data()[0])) {
        return false;
    }

    for (usize index = 1; index < name.ByteCount(); ++index) {
        const char value = name.Data()[index];
        if (!IsAsciiLetter(value) && !IsAsciiDigit(value) && value != '_') {
            return false;
        }
    }

    return true;
}

bool IsBlankText(StringView text) noexcept {
    const auto* bytes = reinterpret_cast<const uint8*>(text.Data());
    usize index = 0;
    while (index < text.ByteCount()) {
        // 올바른 UTF-8이므로 첫 byte로 길이를 안다.
        const uint8 lead = bytes[index];
        uint32 code = 0;
        usize length = 1;
        if (lead < 0x80) {
            code = lead;
        } else if ((lead & 0xE0) == 0xC0) {
            code = lead & 0x1F;
            length = 2;
        } else if ((lead & 0xF0) == 0xE0) {
            code = lead & 0x0F;
            length = 3;
        } else {
            code = lead & 0x07;
            length = 4;
        }

        if (index + length > text.ByteCount()) {
            return false;
        }

        for (usize next = 1; next < length; ++next) {
            code = (code << 6) | (bytes[index + next] & 0x3F);
        }

        if (!IsWhiteSpaceCodePoint(code)) {
            return false;
        }

        index += length;
    }

    return true;
}

StringView JoinNames(Span<const StringView> names, Span<char> out) noexcept {
    FixedStringBuilder text{out};
    for (usize index = 0; index < names.Size(); ++index) {
        (void)text.TryAppend(index == 0 ? StringView() : StringView(", "));
        (void)text.TryAppend(names[index]);
    }

    return text.View();
}

StringView JoinSetNames(DescriptorValueSet set, Span<const StringView> names,
                        Span<char> out) noexcept {
    FixedStringBuilder text{out};
    bool first = true;
    for (usize index = 0; index < names.Size(); ++index) {
        if (set.listed && (set.bits & (1u << index)) == 0) {
            continue;
        }

        (void)text.TryAppend(first ? StringView() : StringView(", "));
        (void)text.TryAppend(names[index]);
        first = false;
    }

    return text.View();
}

DescriptorReader::DescriptorReader(StringView path, Span<char> error) noexcept
    : path_(path), error_(error) {
    error_[0] = '\0';
}

bool DescriptorReader::OutOfMemory() noexcept {
    return Fail(ErrorCode::OutOfMemory, "out of memory while reading the descriptor.");
}

bool DescriptorReader::ReadName(StringView extension, StringView& name,
                                StringView& folder) noexcept {
    // 마지막 구분자 뒤가 파일 이름, 그 앞 구분자 사이가 폴더 이름이다.
    usize start = path_.ByteCount();
    while (start != 0 && !IsSeparator(path_.Data()[start - 1])) {
        --start;
    }

    const StringView fileName(path_.Data() + start, path_.ByteCount() - start);
    folder = StringView();
    if (start != 0) {
        usize folderStart = start - 1;
        while (folderStart != 0 && !IsSeparator(path_.Data()[folderStart - 1])) {
            --folderStart;
        }

        folder = StringView(path_.Data() + folderStart, start - 1 - folderStart);
    }

    if (!fileName.EndsWith(extension, StringComparison::CaseSensitive)) {
        return Corrupt("descriptor file must end with '{}'.", extension);
    }

    name = StringView(fileName.Data(), fileName.ByteCount() - extension.ByteCount());
    if (!IsDescriptorIdentifier(name)) {
        return Corrupt("descriptor name '{}' must be an identifier (letters, digits, '_').", name);
    }

    return true;
}

bool DescriptorReader::Parse(JsonDocument& document) noexcept {
    Array<uint8> bytes(ProjectsAllocator());
    bool existed = false;
    if (auto read = ReadWholeFile(platform::PhysicalFileSystem(), path_, MaxDescriptorFileBytes,
                                  bytes, existed);
        !read) {
        if (read.Error() == ErrorCode::CapacityExceeded) {
            return Fail(read.Error(), "descriptor file is larger than 1 MiB.");
        }

        return Fail(read.Error(), "descriptor file cannot be read ({}).",
                    StringView(ErrorCodeName(read.Error())));
    }

    if (!existed) {
        return Fail(ErrorCode::NotFound, "descriptor file does not exist.");
    }

    JsonReadOptions options;
    options.maxInputBytes = MaxDescriptorFileBytes;
    options.maxDepth = MaxDescriptorDepth;
    const JsonError parsed = document.Parse(
        StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()), options);
    if (!parsed.Succeeded()) {
        if (parsed.code == JsonErrorCode::OutOfMemory) {
            return OutOfMemory();
        }

        if (parsed.code == JsonErrorCode::InvalidUtf8) {
            return Corrupt("descriptor file is not valid UTF-8.");
        }

        return Corrupt("invalid JSON at {}:{}: {}.", parsed.position.line, parsed.position.column,
                       StringView(JsonErrorMessage(parsed.code)));
    }

    if (!document.Root().IsObject()) {
        return Corrupt("descriptor root must be a JSON object.");
    }

    return true;
}

bool DescriptorReader::RequireKeys(JsonValue object, StringView what,
                                   Span<const StringView> allowed) noexcept {
    for (usize index = 0; index < object.Size(); ++index) {
        const StringView key = object.KeyAt(index);
        if (FindName(allowed, key) == IndexNone) {
            return Corrupt("unknown {} field '{}'.", what, key);
        }
    }

    return true;
}

bool DescriptorReader::ReadFileVersion(JsonValue root) noexcept {
    int64 version = 0;
    if (!RequiredInt(root, "fileVersion", version)) {
        return false;
    }

    if (version != DescriptorFileVersion) {
        return Corrupt("fileVersion {} is not supported (supported: {}).", version,
                       DescriptorFileVersion);
    }

    return true;
}

bool DescriptorReader::OptionalString(JsonValue owner, StringView key, StringView& out,
                                      bool& present) noexcept {
    const JsonValue value = owner.Find(key);
    present = value.IsValid();
    out = StringView();
    if (!present) {
        return true;
    }

    if (!value.IsString()) {
        return Corrupt("{} must be a JSON string.", key);
    }

    out = value.GetString();
    return true;
}

bool DescriptorReader::RequiredString(JsonValue owner, StringView key, StringView& out) noexcept {
    bool present = false;
    if (!OptionalString(owner, key, out, present)) {
        return false;
    }

    if (!present || IsBlankText(out)) {
        return Corrupt("'{}' is required and must be a non-empty string.", key);
    }

    return true;
}

bool DescriptorReader::RequiredIdentifier(JsonValue owner, StringView key,
                                          StringView& out) noexcept {
    if (!RequiredString(owner, key, out)) {
        return false;
    }

    if (!IsDescriptorIdentifier(out)) {
        return Corrupt("'{}' is not a valid name (letters, digits, '_', max 64).", out);
    }

    return true;
}

bool DescriptorReader::RequiredInt(JsonValue owner, StringView key, int64& out) noexcept {
    const JsonValue value = owner.Find(key);
    if (!value.IsValid()) {
        return Corrupt("'{}' is required.", key);
    }

    const Result<int64> number =
        value.IsNumber() ? value.TryGetInt64() : Result<int64>::Failure(ErrorCode::InvalidArgument);
    if (!number || number.Value() < MinInt32 || number.Value() > MaxInt32) {
        return Corrupt("'{}' must be an integer.", key);
    }

    out = number.Value();
    return true;
}

bool DescriptorReader::OptionalBool(JsonValue owner, StringView key, bool& out,
                                    bool& present) noexcept {
    const JsonValue value = owner.Find(key);
    present = value.IsValid();
    if (!present) {
        return true;
    }

    if (!value.IsBool()) {
        return Corrupt("'{}' must be true or false.", key);
    }

    out = value.GetBool();
    return true;
}

bool DescriptorReader::RequiredEnum(JsonValue owner, StringView key, Span<const StringView> names,
                                    uint32& out) noexcept {
    StringView text;
    if (!RequiredString(owner, key, text)) {
        return false;
    }

    const usize found = FindName(names, text);
    if (found == IndexNone) {
        char list[ListTextBytes];
        return Corrupt("'{}' value '{}' is not one of: {}.", key, text,
                       JoinNames(names, Span<char>(list)));
    }

    out = static_cast<uint32>(found);
    return true;
}

bool DescriptorReader::ReadValueSet(JsonValue value, StringView what, Span<const StringView> names,
                                    DescriptorValueSet& out) noexcept {
    if (!value.IsArray()) {
        return Corrupt("{} must be a JSON array.", what);
    }

    DescriptorValueSet set{.bits = 0, .listed = true};
    for (usize index = 0; index < value.Size(); ++index) {
        const JsonValue item = value.At(index);
        if (!item.IsString()) {
            return Corrupt("{}[] must be a JSON string.", what);
        }

        const StringView text = item.GetString();
        const usize found = FindName(names, text);
        if (found == IndexNone) {
            char list[ListTextBytes];
            return Corrupt("unknown value '{}' in {} (expected: {}).", text, what,
                           JoinNames(names, Span<char>(list)));
        }

        const uint32 bit = 1u << found;
        if ((set.bits & bit) != 0) {
            return Corrupt("{} lists '{}' twice.", what, text);
        }

        set.bits |= bit;
    }

    if (value.Size() == 0) {
        return Corrupt("{} must not be empty (leave the field out to allow every value).", what);
    }

    out = set;
    return true;
}

bool DescriptorReader::OptionalValueSet(JsonValue owner, StringView key, StringView what,
                                        Span<const StringView> names,
                                        DescriptorValueSet& out) noexcept {
    out = DescriptorValueSet{};
    const JsonValue value = owner.Find(key);
    if (!value.IsValid()) {
        return true;
    }

    char whatText[WhatTextBytes];
    FixedStringBuilder whatBuilder{Span<char>(whatText)};
    (void)whatBuilder.TryAppendFormat("{} '{}'", what, key);
    return ReadValueSet(value, whatBuilder.View(), names, out);
}

bool DescriptorReader::ReadModules(JsonValue root, Array<ModuleDescriptor>& out) noexcept {
    out.Clear();
    const JsonValue modules = root.Find("modules");
    if (!modules.IsValid()) {
        return true;
    }

    if (!modules.IsArray()) {
        return Corrupt("modules must be a JSON array.");
    }

    if (!out.TryReserve(modules.Size())) {
        return OutOfMemory();
    }

    for (usize index = 0; index < modules.Size(); ++index) {
        const JsonValue module = modules.At(index);
        if (!module.IsObject()) {
            return Corrupt("modules[] must be a JSON object.");
        }

        ModuleDescriptor read;
        if (!RequireKeys(module, "module", Span<const StringView>(ModuleKeys)) ||
            !RequiredIdentifier(module, "name", read.name)) {
            return false;
        }

        // 대소문자만 다른 모듈은 대소문자를 구분하지 않는 파일 시스템에서 같은 폴더가 된다.
        for (const ModuleDescriptor& earlier : out) {
            if (EqualsIgnoringAsciiCase(earlier.name, read.name)) {
                return Corrupt("duplicate module '{}'.", read.name);
            }
        }

        uint32 type = 0;
        if (!RequiredEnum(module, "type", Span<const StringView>(DescriptorModuleTypeNames),
                          type)) {
            return false;
        }

        read.type = static_cast<DescriptorModuleType>(type);
        if (module.Find("loadingPhase").IsValid()) {
            uint32 phase = 0;
            if (!RequiredEnum(module, "loadingPhase",
                              Span<const StringView>(DescriptorLoadingPhaseNames), phase)) {
                return false;
            }

            read.loadingPhase = static_cast<DescriptorLoadingPhase>(phase);
        }

        const JsonValue platforms = module.Find("platforms");
        if (platforms.IsValid()) {
            char whatText[WhatTextBytes];
            FixedStringBuilder whatBuilder{Span<char>(whatText)};
            (void)whatBuilder.TryAppendFormat("modules '{}' platforms", read.name);
            if (!ReadValueSet(platforms, whatBuilder.View(),
                              Span<const StringView>(DescriptorPlatformNames), read.platforms)) {
                return false;
            }
        }

        bool present = false;
        if (!OptionalBool(module, "requiresEditorData", read.requiresEditorData, present)) {
            return false;
        }

        if (!out.TryPushBack(read)) {
            return OutOfMemory();
        }
    }

    return true;
}

bool DescriptorReader::ReadReferences(JsonValue root, bool dependencies,
                                      Array<PluginReference>& out) noexcept {
    out.Clear();
    const JsonValue plugins = root.Find("plugins");
    if (!plugins.IsValid()) {
        return true;
    }

    if (!plugins.IsArray()) {
        return Corrupt("plugins must be a JSON array.");
    }

    if (!out.TryReserve(plugins.Size())) {
        return OutOfMemory();
    }

    for (usize index = 0; index < plugins.Size(); ++index) {
        const JsonValue reference = plugins.At(index);
        if (!reference.IsObject()) {
            return Corrupt("plugins[] must be a JSON object.");
        }

        // 플러그인의 의존 참조는 조건을 받지 않는다(Docs/Design/BuildTargets 3.6절 BD23).
        const Span<const StringView> keys = dependencies ? Span<const StringView>(DependencyKeys)
                                                         : Span<const StringView>(ReferenceKeys);
        PluginReference read;
        if (!RequireKeys(reference, "plugin reference", keys) ||
            !RequiredIdentifier(reference, "name", read.name)) {
            return false;
        }

        for (const PluginReference& earlier : out) {
            if (EqualsIgnoringAsciiCase(earlier.name, read.name)) {
                return Corrupt("duplicate plugin reference '{}'.", read.name);
            }
        }

        bool present = false;
        if (!OptionalBool(reference, "enabled", read.enabled, present)) {
            return false;
        }

        if (!present) {
            return Corrupt("plugin reference '{}' requires 'enabled'.", read.name);
        }

        // 플러그인의 plugins는 의존 목록이다. 의존을 끄는 표기는 뜻이 없으므로 받지 않는다.
        if (dependencies && !read.enabled) {
            return Corrupt("plugin dependency '{}' must have \"enabled\": true.", read.name);
        }

        char whatText[WhatTextBytes];
        FixedStringBuilder whatBuilder{Span<char>(whatText)};
        (void)whatBuilder.TryAppendFormat("plugin reference '{}'", read.name);
        if (!OptionalValueSet(reference, "targets", whatBuilder.View(),
                              Span<const StringView>(DescriptorTargetTypeNames), read.targets) ||
            !OptionalValueSet(reference, "platforms", whatBuilder.View(),
                              Span<const StringView>(DescriptorPlatformNames), read.platforms) ||
            !OptionalValueSet(reference, "configurations", whatBuilder.View(),
                              Span<const StringView>(DescriptorConfigurationNames),
                              read.configurations)) {
            return false;
        }

        if (read.HasConditions() && !read.enabled) {
            return Corrupt("plugin reference '{}' has conditions but \"enabled\": false; "
                           "conditions apply only to enabled references.",
                           read.name);
        }

        if (!out.TryPushBack(read)) {
            return OutOfMemory();
        }
    }

    return true;
}

} // namespace rocks::detail
