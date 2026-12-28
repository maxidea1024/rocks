#include <Projects/PluginDescriptor.h>

#include "DescriptorReader.h"
#include "ProjectsAllocator.h"

#include <Platform/Fatal.h>
#include <Projects/DescriptorValues.h>

namespace rocks {

namespace {

constexpr StringView PluginKeys[] = {"fileVersion", "version",   "versionName",      "friendlyName",
                                     "description", "category",  "enabledByDefault", "modules",
                                     "plugins",     "platforms", "gameFeature"};
constexpr StringView GameFeatureKeys[] = {"initialState"};

} // namespace

PluginDescriptor::PluginDescriptor() noexcept
    : path_(detail::ProjectsAllocator()), document_(detail::ProjectsAllocator()),
      modules_(detail::ProjectsAllocator()), dependencies_(detail::ProjectsAllocator()) {
}

PluginDescriptor::~PluginDescriptor() noexcept = default;

void PluginDescriptor::Clear() noexcept {
    modules_.Clear();
    dependencies_.Clear();
    document_.Clear();
    path_.Clear();
    name_ = StringView();
    versionName_ = StringView();
    friendlyName_ = StringView();
    description_ = StringView();
    category_ = StringView();
    platforms_ = DescriptorValueSet{};
    version_ = 0;
    enabledByDefault_ = false;
    isGameFeature_ = false;
    gameFeatureInitialState_ = DescriptorGameFeatureState::Installed;
}

StringView PluginDescriptor::FilePath() const noexcept {
    return path_.IsEmpty() ? StringView() : StringView(path_.Data(), path_.Size() - 1);
}

const ModuleDescriptor& PluginDescriptor::Module(usize index) const noexcept {
    if (index >= modules_.Size()) {
        platform::Fatal("PluginDescriptor::Module index out of range");
    }

    return modules_[index];
}

const PluginReference& PluginDescriptor::Dependency(usize index) const noexcept {
    if (index >= dependencies_.Size()) {
        platform::Fatal("PluginDescriptor::Dependency index out of range");
    }

    return dependencies_[index];
}

StringView PluginDescriptor::Directory() const noexcept {
    const StringView path = FilePath();
    usize end = path.ByteCount();
    while (end != 0 && path.Data()[end - 1] != '/' && path.Data()[end - 1] != '\\') {
        --end;
    }

    return path.SliceBytes(0, end == 0 ? 0 : end - 1);
}

StringView PluginDescriptor::ErrorText() const noexcept {
    return StringView(error_);
}

Result<void> PluginDescriptor::TryRead(StringView path) noexcept {
    Clear();
    error_[0] = '\0';
    code_ = ErrorCode::None;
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

bool PluginDescriptor::ReadContent() noexcept {
    detail::DescriptorReader reader(FilePath(), Span<char>(error_, ErrorTextBytes));
    auto failed = [&]() noexcept {
        code_ = reader.Code();
        return false;
    };

    StringView folder;
    if (!reader.ReadName(PluginDescriptorExtension, name_, folder)) {
        return failed();
    }

    if (folder != name_) {
        (void)reader.Corrupt("plugin descriptor name '{}' must match its folder '{}'.", name_,
                             folder);
        return failed();
    }

    if (!reader.Parse(document_)) {
        return failed();
    }

    const JsonValue root = document_.Root();
    if (!reader.RequireKeys(root, "plugin", Span<const StringView>(PluginKeys)) ||
        !reader.ReadFileVersion(root) || !reader.RequiredInt(root, "version", version_)) {
        return failed();
    }

    if (version_ < 1) {
        (void)reader.Corrupt("version must be 1 or greater.");
        return failed();
    }

    bool present = false;
    if (!reader.RequiredString(root, "versionName", versionName_) ||
        !reader.RequiredString(root, "friendlyName", friendlyName_) ||
        !reader.OptionalString(root, "description", description_, present) ||
        !reader.OptionalString(root, "category", category_, present) ||
        !reader.OptionalBool(root, "enabledByDefault", enabledByDefault_, present) ||
        !reader.ReadModules(root, modules_) || !reader.ReadReferences(root, true, dependencies_) ||
        !reader.OptionalValueSet(root, "platforms", "plugin",
                                 Span<const StringView>(DescriptorPlatformNames), platforms_) ||
        !ReadGameFeature(reader, root)) {
        return failed();
    }

    return true;
}

bool PluginDescriptor::ReadGameFeature(detail::DescriptorReader& reader, JsonValue root) noexcept {
    const JsonValue feature = root.Find("gameFeature");
    if (!feature.IsValid()) {
        return true;
    }

    if (!feature.IsObject()) {
        return reader.Corrupt("gameFeature must be a JSON object.");
    }

    uint32 state = 0;
    if (!reader.RequireKeys(feature, "gameFeature", Span<const StringView>(GameFeatureKeys)) ||
        !reader.RequiredEnum(feature, "initialState",
                             Span<const StringView>(DescriptorGameFeatureStateNames), state)) {
        return false;
    }

    isGameFeature_ = true;
    gameFeatureInitialState_ = static_cast<DescriptorGameFeatureState>(state);
    return true;
}

} // namespace rocks
