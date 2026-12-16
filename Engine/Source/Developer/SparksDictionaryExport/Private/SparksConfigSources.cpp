#include <SparksDictionaryExport/SparksConfigSources.h>

#include <Core/Move.h>
#include <Core/Text/Path.h>
#include <InputActions/ActionNameDictionary.h>
#include <InputActions/ActionNameDictionaryBuilder.h>
#include <Platform/File.h>
#include <Tags/TagDictionary.h>
#include <Tags/TagDictionaryBuilder.h>

// Sparks 사전 원천 폴더 규칙(Docs/Design/ScriptRuntime/38-EI6f3b.ko.md 32.129절 b2-D4).
namespace rocks {

namespace {

// config를 out에 한 번만 더한다(빈 이름은 건너뛴다).
Result<void> AddSparksConfigDirectory(Allocator& allocator, StringView config,
                                      Array<String>& out) noexcept {
    if (config.IsEmpty()) {
        return Result<void>::Success();
    }

    for (const String& known : out) {
        if (known.View() == config) {
            return Result<void>::Success();
        }
    }

    String copy(allocator);
    if (auto assigned = copy.TryAssign(config); !assigned) {
        return assigned;
    }

    return out.TryPushBack(Move(copy));
}

// 원천 폴더 config/name을 builder에 더한다(없는 폴더는 건너뛴다).
template <class Builder>
Result<void> AddSparksSourceDirectory(Allocator& allocator, Builder& builder, StringView config,
                                      StringView name) noexcept {
    auto directory = Path::Combine(allocator, config, name);
    if (!directory) {
        return Result<void>::Failure(directory.Error());
    }

    return builder.TryAddDirectory(platform::PhysicalFileSystem(), directory.Value().View());
}

} // namespace

Result<void> CollectSparksConfigDirectories(Allocator& allocator, StringView engineDirectory,
                                            StringView projectConfigDirectory,
                                            Array<String>& out) noexcept {
    if (!engineDirectory.IsEmpty()) {
        auto engineConfig = Path::Combine(allocator, engineDirectory, "Config");
        if (!engineConfig) {
            return Result<void>::Failure(engineConfig.Error());
        }

        if (auto added = AddSparksConfigDirectory(allocator, engineConfig.Value().View(), out);
            !added) {
            return added;
        }
    }

    return AddSparksConfigDirectory(allocator, projectConfigDirectory, out);
}

Result<void> AddSparksTagSources(Allocator& allocator, tags::TagDictionaryBuilder& builder,
                                 Span<const String> configs) noexcept {
    if (auto natives = builder.TryAddRegisteredNatives(); !natives) {
        return natives;
    }

    for (const String& config : configs) {
        if (auto added = AddSparksSourceDirectory(allocator, builder, config.View(),
                                                  SparksTagSourceDirectoryName);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AddSparksActionSources(Allocator& allocator,
                                    input::ActionNameDictionaryBuilder& builder,
                                    Span<const String> configs) noexcept {
    for (const String& config : configs) {
        if (auto added = AddSparksSourceDirectory(allocator, builder, config.View(),
                                                  SparksActionSourceDirectoryName);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> BuildSparksTagDictionary(Allocator& allocator, Span<const String> configs,
                                      tags::TagDictionary& out,
                                      StringBuilderBase& report) noexcept {
    tags::TagDictionaryBuilder builder(allocator);
    if (auto added = AddSparksTagSources(allocator, builder, configs); !added) {
        return added;
    }

    return builder.TryBuild(out, report);
}

Result<void> BuildSparksActionDictionary(Allocator& allocator, Span<const String> configs,
                                         input::ActionNameDictionary& out,
                                         StringBuilderBase& report) noexcept {
    input::ActionNameDictionaryBuilder builder(allocator);
    if (auto added = AddSparksActionSources(allocator, builder, configs); !added) {
        return added;
    }

    return builder.TryBuild(out, report);
}

} // namespace rocks
