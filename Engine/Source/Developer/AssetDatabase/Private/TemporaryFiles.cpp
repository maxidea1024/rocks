#include "AssetDatabaseInternal.h"

#include <AssetDatabase/AssetAliasTable.h>
#include <AssetDatabase/AssetIndexCache.h>
#include <AssetDatabase/TemporaryFiles.h>
#include <Core/FileError.h>

// 고아 임시 파일 정리다(Docs/Design/AssetSystem 7.1절 12·16).
namespace rocks {

namespace {

using asset_database_detail::EditorIsOrphanTempName;
using asset_database_detail::EditorTempStem;

constexpr StringView ContentPrefix = "Content";
constexpr StringView IntermediatePrefix = "Intermediate";
constexpr StringView ConfigPrefix = "Config";
// 엔진 잠금을 잡지 못한 정리 건너뛰기의 실패 이름이다.
constexpr StringView EngineLockFailureName = "Engine/Intermediate/AssetDatabase.lock";

// 열거한 항목 하나다(유효한 UTF-8 이름만 — 임시 파일 이름은 ASCII다).
struct TemporaryChild {
    explicit TemporaryChild(Allocator& allocator) noexcept : name(allocator) {
    }

    TemporaryChild(TemporaryChild&&) noexcept = default;
    TemporaryChild& operator=(TemporaryChild&&) noexcept = default;

    String name;
    platform::FileType type = platform::FileType::File;
};

struct TemporaryCollect {
    Array<TemporaryChild>* children;
    ErrorCode error = ErrorCode::None;
};

bool TemporaryCollectChild(const platform::DirectoryEntry& entry, void* raw) noexcept {
    auto& context = *static_cast<TemporaryCollect*>(raw);
    const StringView name(entry.name, entry.nameBytes);
    if (entry.info.isLink || !name.IsValidUtf8() ||
        (entry.info.type != platform::FileType::File &&
         entry.info.type != platform::FileType::Directory)) {
        return true;
    }

    TemporaryChild child(context.children->GetAllocator());
    if (auto assigned = child.name.TryAssign(name); !assigned) {
        context.error = assigned.Error();
        return false;
    }

    child.type = entry.info.type;
    if (auto pushed = context.children->TryPushBack(Move(child)); !pushed) {
        context.error = pushed.Error();
        return false;
    }

    return true;
}

Result<void> AddTemporaryFailure(Array<TemporaryFileFailure>& failures, StringView prefix,
                                 StringView relative, ErrorCode error) noexcept {
    TemporaryFileFailure failure(failures.GetAllocator());
    // 실패는 늘 Content·Intermediate·Config 아래 항목이다(뿌리 자신의 실패는 호출 오류다).
    const StringView pieces[] = {prefix, "/", relative};
    for (StringView piece : pieces) {
        if (auto appended = failure.path.TryAppend(piece); !appended) {
            return appended;
        }
    }

    failure.error = error;
    return failures.TryPushBack(Move(failure));
}

// 이름 판정이다.
using TemporaryMatch = bool (*)(StringView name) noexcept;

// Intermediate의 캐시 쓰기 임시 이름(`AssetIndex.cache.<guid>.tmp`)인지다.
bool IsCacheTemporaryName(StringView name) noexcept {
    return EditorTempStem(name) == AssetIndexCacheFileName;
}

// Config의 별칭 표 쓰기 임시 이름(`AssetAliases.json.<guid>.tmp` — 7.1절 17 A2e1)인지다.
bool IsAliasTemporaryName(StringView name) noexcept {
    return EditorTempStem(name) == AssetAliasFileName;
}

// root(절대 경로) 아래를 recursive면 하위 디렉터리까지 걸어 matches 이름의 파일을 지운다.
Result<void> DeleteTemporaryUnder(platform::FileSystem& files, StringView root, StringView prefix,
                                  bool recursive, TemporaryMatch matches, usize& removed,
                                  Array<TemporaryFileFailure>& failures) noexcept {
    Allocator& allocator = failures.GetAllocator();
    Array<String> pending(allocator);
    if (auto pushed = pending.TryPushBack(String(allocator)); !pushed) {
        return pushed;
    }

    while (!pending.IsEmpty()) {
        String relative = Move(pending[pending.Size() - 1]);
        (void)pending.TryPopBack();
        String directory(allocator);
        const StringView pieces[] = {root, relative.IsEmpty() ? "" : "/", relative.View()};
        for (StringView piece : pieces) {
            if (auto appended = directory.TryAppend(piece); !appended) {
                return appended;
            }
        }

        Array<TemporaryChild> children(allocator);
        TemporaryCollect context{&children};
        if (auto listed =
                files.EnumerateDirectory(directory.View().Data(), directory.View().ByteCount(),
                                         &TemporaryCollectChild, &context);
            !listed) {
            if (listed.code == platform::FileCode::NotFound) {
                continue;
            }

            if (relative.IsEmpty()) {
                return Result<void>::Failure(FileErrorCode(listed));
            }

            if (auto added =
                    AddTemporaryFailure(failures, prefix, relative.View(), FileErrorCode(listed));
                !added) {
                return added;
            }

            continue;
        }

        if (context.error != ErrorCode::None) {
            return Result<void>::Failure(context.error);
        }

        for (TemporaryChild& child : children) {
            String childRelative(allocator);
            const StringView childPieces[] = {relative.View(), relative.IsEmpty() ? "" : "/",
                                              child.name.View()};
            for (StringView piece : childPieces) {
                if (auto appended = childRelative.TryAppend(piece); !appended) {
                    return appended;
                }
            }

            if (child.type == platform::FileType::Directory) {
                if (recursive) {
                    if (auto pushed = pending.TryPushBack(Move(childRelative)); !pushed) {
                        return pushed;
                    }
                }

                continue;
            }

            if (!matches(child.name.View())) {
                continue;
            }

            String path(allocator);
            const StringView pathPieces[] = {root, "/", childRelative.View()};
            for (StringView piece : pathPieces) {
                if (auto appended = path.TryAppend(piece); !appended) {
                    return appended;
                }
            }

            if (auto deleted = files.Delete(path.View().Data(), path.View().ByteCount());
                !deleted && deleted.code != platform::FileCode::NotFound) {
                if (auto added = AddTemporaryFailure(failures, prefix, childRelative.View(),
                                                     FileErrorCode(deleted));
                    !added) {
                    return added;
                }

                continue;
            }

            ++removed;
        }
    }

    return Result<void>::Success();
}

// mount의 Content 전체와 Config 바로 아래를 정리한다. 실패 이름은 마운트의 표시 폴더를 앞에 붙인다.
Result<void> DeleteTemporaryInMount(platform::FileSystem& files, const ProjectLayout& layout,
                                    AssetMount mount, usize& removed,
                                    Array<TemporaryFileFailure>& failures) noexcept {
    String content(failures.GetAllocator());
    String config(failures.GetAllocator());
    struct Prefix {
        String& out;
        StringView name;
    };
    const Prefix prefixes[] = {{content, ContentPrefix}, {config, ConfigPrefix}};
    for (const Prefix& prefix : prefixes) {
        const StringView pieces[] = {layout.MountLabel(mount), prefix.name};
        for (StringView piece : pieces) {
            if (auto appended = prefix.out.TryAppend(piece); !appended) {
                return appended;
            }
        }
    }

    if (auto swept = DeleteTemporaryUnder(files, layout.ContentDirectory(mount), content.View(),
                                          true, &EditorIsOrphanTempName, removed, failures);
        !swept) {
        return swept;
    }

    return DeleteTemporaryUnder(files, layout.MountConfigDirectory(mount), config.View(), false,
                                &IsAliasTemporaryName, removed, failures);
}

// owner가 가진 마운트를 모두 정리한다.
Result<void> DeleteTemporaryOwnedBy(platform::FileSystem& files, const ProjectLayout& layout,
                                    AssetMountOwner owner, usize& removed,
                                    Array<TemporaryFileFailure>& failures) noexcept {
    for (usize index = 0; index < layout.MountCount(); ++index) {
        const AssetMount mount = AssetMountAt(index);
        if (!layout.HasMount(mount) || layout.MountOwner(mount) != owner) {
            continue;
        }

        if (auto swept = DeleteTemporaryInMount(files, layout, mount, removed, failures); !swept) {
            return swept;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> DeleteTemporaryOrphans(platform::FileSystem& files, const ProjectLayout& layout,
                                    const AssetDatabaseLock& lock, usize& removed,
                                    Array<TemporaryFileFailure>& failures) noexcept {
    if (!lock.IsHeldFor(layout)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto swept =
            DeleteTemporaryOwnedBy(files, layout, AssetMountOwner::Project, removed, failures);
        !swept) {
        return swept;
    }

    if (auto swept = DeleteTemporaryUnder(files, layout.IntermediateDirectory(), IntermediatePrefix,
                                          false, &IsCacheTemporaryName, removed, failures);
        !swept) {
        return swept;
    }

    // 엔진 루트는 다른 프로젝트 편집기가 함께 쓰므로 엔진 쓰기 잠금을 기다리지 않고 잡았을 때만
    // 정리한다(4.7절 5 "EC1b 구현 세부" 2 — 못 잡으면 쓰는 중일 수 있는 임시 파일을 남긴다). 엔진
    // 전용 배치는 lock이 엔진 잠금이다.
    if (!layout.HasMount(AssetMount::Engine)) {
        return Result<void>::Success();
    }

    const bool engineOnly = layout.Root() == layout.EngineDirectory();
    AssetDatabaseLock engineLock;
    if (!engineOnly) {
        if (auto held = engineLock.AcquireEngine(layout, 0); !held) {
            if (held.Error() == ErrorCode::Busy) {
                return Result<void>::Success();
            }

            // 읽기 전용 엔진 등 — 엔진 정리만 건너뛰고 원인을 실패 항목으로 남긴다.
            TemporaryFileFailure skipped(failures.GetAllocator());
            skipped.error = held.Error();
            if (auto named = skipped.path.TryAssign(EngineLockFailureName); !named) {
                return named;
            }

            return failures.TryPushBack(rocks::Move(skipped));
        }
    }

    return DeleteTemporaryOwnedBy(files, layout, AssetMountOwner::Engine, removed, failures);
}

} // namespace rocks
