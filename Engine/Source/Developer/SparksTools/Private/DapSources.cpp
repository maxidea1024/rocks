#include "DapSources.h"

#include <ContentHashing/ContentHasher.h>
#include <Core/Move.h>

#include "LspText.h"

namespace rocks::sparks::tools::detail {

namespace {

ContentHash DapHashOf(const Array<char>& text) noexcept {
    return ContentHasher::Hash(
        Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.Size()));
}

Result<void> ViewsOf(const Array<String>& texts, Array<StringView>& out) noexcept {
    for (const String& text : texts) {
        if (auto pushed = out.TryPushBack(text.View()); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> DapSources::AddRoot(StringView path) noexcept {
    String root(*allocator_);
    if (auto assigned = root.TryAssign(path); !assigned) {
        return assigned;
    }

    return roots_.TryPushBack(Move(root));
}

Result<void> DapSources::AddSchema(StringView folder) noexcept {
    String full(*allocator_);
    const StringView base = roots_.IsEmpty() ? StringView() : roots_[0].View();
    if (auto made = LspFullPath(folder, base, full); !made) {
        return made;
    }

    return schemas_.TryPushBack(Move(full));
}

Result<bool> DapSources::Refresh(platform::FileSystem& files, StringBuilderBase& problem) noexcept {
    Array<StringView> paths(*allocator_);
    Array<StringView> schemas(*allocator_);
    if (auto listed = ViewsOf(roots_, paths); !listed) {
        return Result<bool>::Failure(listed.Error());
    }

    if (auto listed = ViewsOf(schemas_, schemas); !listed) {
        return Result<bool>::Failure(listed.Error());
    }

    auto made = UniquePtr<Workspace>::TryMake(*allocator_, *allocator_);
    if (!made) {
        return Result<bool>::Failure(made.Error());
    }

    UniquePtr<Workspace> workspace = Move(made.Value());
    bool ioFailure = false;
    auto loaded = workspace->Load(files, paths.View(), schemas.View(), problem, ioFailure);
    if (!loaded || !loaded.Value()) {
        return loaded;
    }

    Array<DapSourceFile> found(*allocator_);
    for (uint32 index = 0; index < workspace->Files().Size(); ++index) {
        const WorkspaceFile& file = workspace->Files()[index];
        if (file.kind != WorkspaceFileKind::Module) {
            continue;
        }

        DapSourceFile source(*allocator_);
        source.index = index;
        source.hash = DapHashOf(file.text);
        if (auto made = LspPathKey(file.full.View(), source.key); !made) {
            return Result<bool>::Failure(made.Error());
        }

        if (auto copied = source.path.TryAssign(file.full.View()); !copied) {
            return Result<bool>::Failure(copied.Error());
        }

        // `Combat/Score.spark`는 `Combat.Score`다.
        const StringView relative = file.modulePath.View();
        const usize length = relative.ByteCount() - SourceExtension.ByteCount();
        usize run = 0;
        for (usize at = 0; at <= length; ++at) {
            if (at != length && relative.Data()[at] != '/') {
                continue;
            }

            if ((run != 0 && !source.module.TryAppend(".")) ||
                !source.module.TryAppend(StringView(relative.Data() + run, at - run))) {
                return Result<bool>::Failure(ErrorCode::OutOfMemory);
            }

            run = at + 1;
        }

        if (auto pushed = found.TryPushBack(Move(source)); !pushed) {
            return Result<bool>::Failure(pushed.Error());
        }
    }

    files_ = Move(found);
    workspace_ = Move(workspace);
    return Result<bool>::Success(true);
}

Result<const DapSourceFile*> DapSources::FindPath(StringView path) const noexcept {
    String key(*allocator_);
    if (auto made = LspPathKey(path, key); !made) {
        return Result<const DapSourceFile*>::Failure(made.Error());
    }

    // 편집기가 주는 경로의 대소문자는 파일 시스템과 다를 수 있다.
    constexpr StringComparison Comparison = ROCKS_PLATFORM_WINDOWS
                                                ? StringComparison::IgnoreAsciiCase
                                                : StringComparison::CaseSensitive;
    for (const DapSourceFile& file : files_) {
        if (file.key.ByteCount() == key.ByteCount() &&
            file.key.View().StartsWith(key.View(), Comparison)) {
            return Result<const DapSourceFile*>::Success(&file);
        }
    }

    return Result<const DapSourceFile*>::Success(nullptr);
}

const DapSourceFile* DapSources::FindModule(StringView module, StringView hash) const noexcept {
    const DapSourceFile* first = nullptr;
    for (const DapSourceFile& file : files_) {
        if (file.module.View() != module) {
            continue;
        }

        if (DapIsSameSource(file, hash)) {
            return &file;
        }

        first = first == nullptr ? &file : first;
    }

    return first;
}

Result<bool> DapSources::IsEdited(platform::FileSystem& files,
                                  const DapSourceFile& file) const noexcept {
    Array<char> text(*allocator_);
    StringView reason;
    auto read = ReadWorkspaceText(files, file.path.View(), text, reason);
    if (!read) {
        return read;
    }

    return Result<bool>::Success(!read.Value() || DapHashOf(text) != file.hash);
}

bool DapIsSameSource(const DapSourceFile& file, StringView hash) noexcept {
    char hex[ContentHash::HexBytes + 1];
    file.hash.ToHex(hex);
    return StringView(hex, ContentHash::HexBytes) == hash;
}

} // namespace rocks::sparks::tools::detail
