#include "ConfigState.h"

#include <Base/NumericLimits.h>
#include <Config/ConfigLoader.h>
#include <Config/UserConfig.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Clock.h>

namespace rocks::config {

using detail::ConfigState;

namespace detail {

namespace {

ErrorCode ToErrorCode(platform::FileCode code) noexcept {
    switch (code) {
    case platform::FileCode::NotFound:
        return ErrorCode::NotFound;
    case platform::FileCode::OutOfMemory:
        return ErrorCode::OutOfMemory;
    case platform::FileCode::Busy:
        return ErrorCode::Busy;
    case platform::FileCode::Unsupported:
        return ErrorCode::Unsupported;
    case platform::FileCode::Overflow:
        return ErrorCode::Overflow;
    default:
        return ErrorCode::InvalidArgument;
    }
}

} // namespace

Result<bool> ReadWholeFile(platform::FileSystem& files, StringView path,
                           Array<char>& out) noexcept {
    out.Clear();
    bool exists = false;
    if (auto checked = files.FileExists(path.Data(), path.ByteCount(), exists); !checked) {
        return Result<bool>::Failure(ToErrorCode(checked.code));
    }

    if (!exists) {
        return Result<bool>::Success(false);
    }

    platform::File file;
    if (auto opened =
            file.Open(files, path.Data(), path.ByteCount(), platform::FileOpenMode::ReadExisting);
        !opened) {
        return Result<bool>::Failure(ToErrorCode(opened.code));
    }

    uint64 size = 0;
    platform::FileStatus status = file.Size(size);
    if (status && size > static_cast<uint64>(NumericLimits<usize>::Max())) {
        status.code = platform::FileCode::Overflow;
    }

    Result<void> resized = Result<void>::Success();
    if (status) {
        resized = out.TryResize(static_cast<usize>(size));
    }

    if (status && resized && size != 0) {
        status = file.ReadExact(out.Data(), static_cast<usize>(size)).status;
    }

    const platform::FileStatus closed = file.Close();
    if (!resized) {
        return Result<bool>::Failure(resized.Error());
    }

    if (!status || !closed) {
        return Result<bool>::Failure(ToErrorCode(!status ? status.code : closed.code));
    }

    return Result<bool>::Success(true);
}

} // namespace detail

namespace {

// 파일 하나를 넣은 결과다.
enum class LoadOutcome : uint8 {
    // 파일이 없다(거부가 아니다).
    Missing,
    Added,
    // 진단으로 거부됐다.
    Rejected,
};

// 파일 하나의 자리다. root 아래 `Config/[<folder>/]<branch>`다.
struct LayerFile {
    ConfigLayer layer = ConfigLayer::Engine;
    StringView root{};
    StringView folder{};
};

// 파일 하나를 층으로 넣는다. tag가 비면 Config 폴더 기준 상대 이름을 쓴다.
Result<LoadOutcome> LoadOne(ConfigContext& context, platform::FileSystem& files,
                            const LayerFile& source, StringView branch, StringView tag,
                            Array<char>& buffer) noexcept {
    ConfigState& state = *context.State();
    const bool user = source.layer == ConfigLayer::User;
    StringBuilder<256> name(state.allocator);
    if (!source.folder.IsEmpty()) {
        static_cast<void>(name.TryAppend(source.folder));
        static_cast<void>(name.TryAppend("/"));
    }

    static_cast<void>(name.TryAppend(branch));
    static_cast<void>(name.TryAppend(user ? UserConfigFileExtension : ConfigFileExtension));
    StringBuilder<256> path(state.allocator);
    static_cast<void>(path.TryAppend(source.root));
    static_cast<void>(path.TryAppend("/Config/"));
    static_cast<void>(path.TryAppend(name.View()));
    if (auto status = name.Status(); !status) {
        return Result<LoadOutcome>::Failure(status.Error());
    }

    if (auto status = path.Status(); !status) {
        return Result<LoadOutcome>::Failure(status.Error());
    }

    auto read = detail::ReadWholeFile(files, path.View(), buffer);
    if (!read) {
        return Result<LoadOutcome>::Failure(read.Error());
    }

    if (!read.Value()) {
        return Result<LoadOutcome>::Success(LoadOutcome::Missing);
    }

    // 사용자 층은 오래된 파일을 위해 관대하게 읽는다(모르는 키는 경고 후 버린다 — 8절).
    const StringView text(buffer.Data(), buffer.Size());
    const StringView group = tag.IsEmpty() ? name.View() : tag;
    auto added = user ? AddUserFileText(context, group, branch, path.View(), text)
                      : context.AddLayerText(source.layer, group, branch, path.View(), text);
    if (!added) {
        if (added.Error() == ErrorCode::InvalidArgument) {
            return Result<LoadOutcome>::Success(LoadOutcome::Rejected);
        }

        return Result<LoadOutcome>::Failure(added.Error());
    }

    return Result<LoadOutcome>::Success(LoadOutcome::Added);
}

// 플랫폼 폴더(약한 것부터 — 부모 사슬 → 플랫폼)를 out 뒤에 붙인다.
Result<void> AppendPlatformFolders(const ConfigState& state, Array<StringView>& out) noexcept {
    for (const String& parent : state.platformParents) {
        if (auto pushed = out.TryPushBack(parent.View()); !pushed) {
            return pushed;
        }
    }

    return state.platform.IsEmpty() ? Result<void>::Success()
                                    : out.TryPushBack(state.platform.View());
}

// 폴더 하나의 파일 자리(공용 → 플랫폼 폴더)를 out 뒤에 붙인다.
Result<void> AppendLayerFiles(ConfigLayer common, ConfigLayer platform, StringView root,
                              Span<const StringView> platforms, Array<LayerFile>& out) noexcept {
    if (auto pushed = out.TryPushBack(LayerFile{common, root, {}}); !pushed) {
        return pushed;
    }

    for (const StringView folder : platforms) {
        if (auto pushed = out.TryPushBack(LayerFile{platform, root, folder}); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 등록된 branch마다 sources의 파일을 순서대로 넣는다. 거부된 파일이 있어도 끝까지 읽어 진단을
// 모은다. 반환: 넣은 파일 수. 거부가 있었으면 InvalidArgument다.
Result<uint32> LoadBranches(ConfigContext& context, platform::FileSystem& files,
                            Span<const LayerFile> sources, StringView tag) noexcept {
    ConfigState& state = *context.State();
    Array<char> buffer(state.allocator);
    uint32 added = 0;
    bool rejected = false;
    // branch 목록은 AddLayerText 도중 바뀌지 않는다(등록은 이 함수 밖에서만 한다).
    for (usize branchIndex = 0; branchIndex < state.branches.Size(); ++branchIndex) {
        const StringView branch = state.branches[branchIndex].View();
        for (const LayerFile& source : sources) {
            auto loaded = LoadOne(context, files, source, branch, tag, buffer);
            if (!loaded) {
                return Result<uint32>::Failure(loaded.Error());
            }

            added += loaded.Value() == LoadOutcome::Added ? 1u : 0u;
            rejected = rejected || loaded.Value() == LoadOutcome::Rejected;
        }
    }

    return rejected ? Result<uint32>::Failure(ErrorCode::InvalidArgument)
                    : Result<uint32>::Success(added);
}

} // namespace

Result<void> LoadConfigFiles(ConfigContext& context, platform::FileSystem& files) noexcept {
    ConfigState* state = context.State();
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (platform::CurrentThreadId() != state->owner) {
        return Result<void>::Failure(ErrorCode::WrongThread);
    }

    Array<StringView> platforms(state->allocator);
    if (auto listed = AppendPlatformFolders(*state, platforms); !listed) {
        return listed;
    }

    StringBuilder<256> user(state->allocator);
    const bool readUser =
        state->mode == ConfigMode::Standard &&
        !state->directories[static_cast<usize>(ConfigPathToken::UserDataDir)].IsEmpty() &&
        !state->projectName.IsEmpty();
    if (readUser) {
        static_cast<void>(user.TryAppend(
            state->directories[static_cast<usize>(ConfigPathToken::UserDataDir)].View()));
        static_cast<void>(user.TryAppend("/"));
        static_cast<void>(user.TryAppend(state->projectName.View()));
        if (auto status = user.Status(); !status) {
            return status;
        }
    }

    const StringView engine =
        state->directories[static_cast<usize>(ConfigPathToken::EngineDir)].View();
    const StringView project =
        state->directories[static_cast<usize>(ConfigPathToken::ProjectDir)].View();
    Array<LayerFile> sources(state->allocator);
    if (!engine.IsEmpty()) {
        if (auto listed = AppendLayerFiles(ConfigLayer::Engine, ConfigLayer::EnginePlatform, engine,
                                           platforms.View(), sources);
            !listed) {
            return listed;
        }
    }

    if (!project.IsEmpty()) {
        if (auto listed = AppendLayerFiles(ConfigLayer::Project, ConfigLayer::ProjectPlatform,
                                           project, platforms.View(), sources);
            !listed) {
            return listed;
        }
    }

    if (readUser) {
        if (auto pushed = sources.TryPushBack(LayerFile{ConfigLayer::User, user.View(), {}});
            !pushed) {
            return pushed;
        }
    }

    auto loaded = LoadBranches(context, files, sources.View(), {});
    return loaded ? Result<void>::Success() : Result<void>::Failure(loaded.Error());
}

Result<uint32> LoadTaggedConfigFiles(ConfigContext& context, platform::FileSystem& files,
                                     ConfigLayer layer, StringView tag,
                                     StringView directory) noexcept {
    ConfigState* state = context.State();
    // 품질 묶음 층은 묶음 펼침만 쓴다. 파일이 하나도 없어도 틀린 층은 여기서 알린다.
    const bool allowed = IsConfigLayer(layer) && layer != ConfigLayer::CodeDefault &&
                         layer != ConfigLayer::Quality && layer != ConfigLayer::User;
    if (state == nullptr || !allowed || tag.IsEmpty() || directory.IsEmpty()) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    if (platform::CurrentThreadId() != state->owner) {
        return Result<uint32>::Failure(ErrorCode::WrongThread);
    }

    Array<StringView> platforms(state->allocator);
    Array<LayerFile> sources(state->allocator);
    auto listed = AppendPlatformFolders(*state, platforms);
    if (listed) {
        listed = AppendLayerFiles(layer, layer, directory, platforms.View(), sources);
    }

    if (!listed) {
        return Result<uint32>::Failure(listed.Error());
    }

    auto loaded = LoadBranches(context, files, sources.View(), tag);
    if (loaded) {
        return loaded;
    }

    // 넣은 것이 남지 않게 한다. 반쯤 적용한 설정은 아무도 원하지 않는다.
    if (auto removed = context.Unset(layer, tag); !removed) {
        return Result<uint32>::Failure(removed.Error());
    }

    return loaded;
}

Result<uint32> AddCommandLineAssignments(ConfigContext& context,
                                         Span<const StringView> arguments) noexcept {
    uint32 added = 0;
    ErrorCode first = ErrorCode::None;
    for (const StringView argument : arguments) {
        if (!argument.StartsWith(SetArgumentPrefix, StringComparison::CaseSensitive)) {
            continue;
        }

        const StringView assignment =
            argument.TryRightBytes(argument.ByteCount() - SetArgumentPrefix.ByteCount()).Value();
        StringView target;
        StringView value;
        ErrorCode error = ErrorCode::None;
        if (!assignment.Split("=", target, value, StringComparison::CaseSensitive) ||
            target.IsEmpty()) {
            error = ErrorCode::InvalidArgument;
        } else if (auto queued =
                       context.AddAssignment(ConfigLayer::Session, "--set", target, value);
                   !queued) {
            error = queued.Error();
        } else {
            ++added;
        }

        if (error != ErrorCode::None && first == ErrorCode::None) {
            first = error;
        }
    }

    return first == ErrorCode::None ? Result<uint32>::Success(added)
                                    : Result<uint32>::Failure(first);
}

} // namespace rocks::config
