#include <Projects/ProjectDescriptor.h>

#include "DescriptorReader.h"
#include "ProjectsAllocator.h"

#include <Platform/Fatal.h>
#include <Projects/ProjectLocation.h>

namespace rocks {

namespace {

constexpr StringView ProjectKeys[] = {"fileVersion",    "engineVersion", "engineAssociation",
                                      "description",    "modules",       "plugins",
                                      "targetPlatforms"};
// engineVersion 각 자리의 최대값이다(C# ushort).
constexpr uint32 MaxEngineVersionPart = 65535;
// 오류 문장의 플랫폼 목록 칸 크기다.
constexpr usize PlatformListBytes = 128;

// "0" 또는 앞자리 0 없는 10진수이고 MaxEngineVersionPart 이하인가다.
bool ParseVersionPart(StringView text, uint16& out) noexcept {
    if (text.IsEmpty() || (text.ByteCount() > 1 && text.Data()[0] == '0')) {
        return false;
    }

    uint32 value = 0;
    for (usize index = 0; index < text.ByteCount(); ++index) {
        const char digit = text.Data()[index];
        if (digit < '0' || digit > '9') {
            return false;
        }

        value = value * 10 + static_cast<uint32>(digit - '0');
        if (value > MaxEngineVersionPart) {
            return false;
        }
    }

    out = static_cast<uint16>(value);
    return true;
}

} // namespace

ProjectDescriptor::ProjectDescriptor() noexcept
    : path_(detail::ProjectsAllocator()), document_(detail::ProjectsAllocator()),
      modules_(detail::ProjectsAllocator()), plugins_(detail::ProjectsAllocator()) {
}

ProjectDescriptor::~ProjectDescriptor() noexcept = default;

void ProjectDescriptor::Clear() noexcept {
    modules_.Clear();
    plugins_.Clear();
    document_.Clear();
    path_.Clear();
    name_ = StringView();
    engineAssociation_ = StringView();
    description_ = StringView();
    targetPlatforms_ = DescriptorValueSet{};
    engineMajor_ = 0;
    engineMinor_ = 0;
}

StringView ProjectDescriptor::FilePath() const noexcept {
    return path_.IsEmpty() ? StringView() : StringView(path_.Data(), path_.Size() - 1);
}

const ModuleDescriptor& ProjectDescriptor::Module(usize index) const noexcept {
    if (index >= modules_.Size()) {
        platform::Fatal("ProjectDescriptor::Module index out of range");
    }

    return modules_[index];
}

const PluginReference& ProjectDescriptor::Plugin(usize index) const noexcept {
    if (index >= plugins_.Size()) {
        platform::Fatal("ProjectDescriptor::Plugin index out of range");
    }

    return plugins_[index];
}

StringView ProjectDescriptor::ErrorText() const noexcept {
    return StringView(error_);
}

Result<void> ProjectDescriptor::TryRead(StringView path) noexcept {
    Clear();
    error_[0] = '\0';
    code_ = ErrorCode::None;
    // 경로를 복사해 두고(이름·오류 문장이 가리킨다) 읽는다. 실패하면 내용을 비운다.
    bool copied = path_.TryReserve(path.ByteCount() + 1).IsOk();
    for (usize index = 0; copied && index < path.ByteCount(); ++index) {
        copied = path_.TryPushBack(path.Data()[index]).IsOk();
    }

    if (!copied || !path_.TryPushBack('\0')) {
        detail::DescriptorReader reader(path, Span<char>(error_, ErrorTextBytes));
        (void)reader.Fail(ErrorCode::OutOfMemory, "out of memory while reading the descriptor.");
        Clear();
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (!ReadContent()) {
        Clear();
        return Result<void>::Failure(code_);
    }

    return Result<void>::Success();
}

bool ProjectDescriptor::ReadContent() noexcept {
    detail::DescriptorReader reader(FilePath(), Span<char>(error_, ErrorTextBytes));
    auto failed = [&]() noexcept {
        code_ = reader.Code();
        return false;
    };

    StringView folder;
    if (!reader.ReadName(ProjectDescriptorExtension, name_, folder) || !reader.Parse(document_)) {
        return failed();
    }

    const JsonValue root = document_.Root();
    StringView engineText;
    if (!reader.RequireKeys(root, "project", Span<const StringView>(ProjectKeys)) ||
        !reader.ReadFileVersion(root) ||
        !reader.RequiredString(root, "engineVersion", engineText)) {
        return failed();
    }

    // "주.부"(앞자리 0 없는 10진, 각 0–65535)다.
    usize dot = IndexNone;
    for (usize index = 0; index < engineText.ByteCount(); ++index) {
        if (engineText.Data()[index] == '.') {
            dot = dot == IndexNone ? index : engineText.ByteCount();
        }
    }

    if (dot >= engineText.ByteCount() ||
        !ParseVersionPart(StringView(engineText.Data(), dot), engineMajor_) ||
        !ParseVersionPart(StringView(engineText.Data() + dot + 1, engineText.ByteCount() - dot - 1),
                          engineMinor_)) {
        (void)reader.Corrupt("engineVersion '{}' must be '<major>.<minor>' in decimal without "
                             "leading zeros, each 0-{} (e.g. '0.1').",
                             engineText, MaxEngineVersionPart);
        return failed();
    }

    const JsonValue platforms = root.Find("targetPlatforms");
    if (platforms.IsValid() &&
        !reader.ReadValueSet(platforms, "targetPlatforms",
                             Span<const StringView>(DescriptorPlatformNames), targetPlatforms_)) {
        return failed();
    }

    if (!reader.ReadReferences(root, false, plugins_)) {
        return failed();
    }

    // 참조의 플랫폼 조건은 프로젝트가 대상으로 하는 플랫폼 안이어야 한다(BuildTargets 3.6절).
    for (const PluginReference& reference : plugins_) {
        if (targetPlatforms_.listed && reference.platforms.listed &&
            (reference.platforms.bits & ~targetPlatforms_.bits) != 0) {
            char list[PlatformListBytes];
            (void)reader.Corrupt(
                "project plugin reference '{}' lists a platform outside targetPlatforms ({}).",
                reference.name,
                detail::JoinSetNames(targetPlatforms_,
                                     Span<const StringView>(DescriptorPlatformNames),
                                     Span<char>(list)));
            return failed();
        }
    }

    bool present = false;
    if (!reader.OptionalString(root, "engineAssociation", engineAssociation_, present)) {
        return failed();
    }

    if (present && detail::IsBlankText(engineAssociation_)) {
        (void)reader.Corrupt("engineAssociation must be an SDK path or a registered SDK id; remove "
                             "the field to pick an SDK by engineVersion.");
        return failed();
    }

    if (!reader.OptionalString(root, "description", description_, present) ||
        !reader.ReadModules(root, modules_)) {
        return failed();
    }

    return true;
}

} // namespace rocks
