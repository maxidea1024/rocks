#include "AssetDatabaseInternal.h"

#include <AssetDatabase/ProjectLayout.h>
#include <Core/Algorithms.h>
#include <Core/Containers/Array.h>
#include <Core/FileError.h>
#include <Core/Text/NameComponent.h>
#include <Core/Text/Path.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Path.h>

// 프로젝트 배치와 경로 대응이다(Docs/Design/AssetSystem 4.2절, 7.1절 10 — A2a).
namespace rocks {

namespace {

constexpr StringView ContentName = "/Content";
constexpr StringView ConfigName = "/Config";
constexpr StringView IntermediateName = "/Intermediate";
constexpr StringView SavedName = "/Saved";
// 엔진 디렉터리 아래를 진단에 적는 앞머리다.
constexpr StringView EngineLabel = "Engine/";

// 경로 임시 저장소의 인라인 byte 수다(넘으면 allocator로 자란다).
constexpr usize LayoutScratchBytes = 512;

Result<void> MakeChild(String& out, StringView root, StringView child) noexcept {
    String made(out.GetAllocator());
    if (auto appended = made.TryAppend(root); !appended) {
        return appended;
    }

    if (auto appended = made.TryAppend(child); !appended) {
        return appended;
    }

    out = Move(made);
    return Result<void>::Success();
}

} // namespace

ProjectLayout::ProjectLayout(Allocator& allocator) noexcept
    : allocator_(&allocator), root_(allocator), engine_(allocator), gameContent_(allocator),
      engineContent_(allocator), engineConfig_(allocator), config_(allocator),
      intermediate_(allocator), saved_(allocator), plugins_(allocator) {
}

namespace {

// root를 절대·정규 경로로 바꾼다(UE FPaths::ConvertRelativePathToFull — 상대 경로는 현재 작업
// 디렉터리 기준). Windows의 현재 드라이브 루트("/x")·드라이브 상대("C:x")는 뜻이 실행 상태에 달려
// 거부한다. 정규화 결과의 구분자는 '/'다.
Result<String> MakeAbsoluteRoot(Allocator& allocator, StringView root) noexcept {
    auto kind = Path::Root(root);
    if (!kind) {
        return Result<String>::Failure(kind.Error());
    }

    switch (kind.Value()) {
    case PathRoot::Relative: {
        Array<char> working(allocator);
        if (auto sized = working.TryResize(MaxNativePathBytes() + 1); !sized) {
            return Result<String>::Failure(sized.Error());
        }

        usize bytes = 0;
        if (auto got = platform::GetStandardDirectory(platform::StandardDirectory::Working,
                                                      working.Data(), working.Size(), bytes);
            !got) {
            return Result<String>::Failure(FileErrorCode(got));
        }

        return Path::MakeAbsolute(allocator, StringView(working.Data(), bytes), root);
    }

    case PathRoot::WindowsCurrentDriveRoot:
    case PathRoot::WindowsDriveRelative:
        return Result<String>::Failure(ErrorCode::InvalidArgument);
    default:
        return Path::Normalize(allocator, root);
    }
}

// 루트뿐인 경로("C:/"·"/")는 끝 '/'를 남기므로 자식은 그 '/' 앞에 붙인다.
StringView ChildPrefix(StringView base) noexcept {
    return StringView(base.Data(), base.EndsWith("/") ? base.ByteCount() - 1 : base.ByteCount());
}

} // namespace

ProjectLayout::PluginMount::PluginMount(Allocator& allocator) noexcept
    : name(allocator), key(allocator), content(allocator), config(allocator), label(allocator),
      dependencies(allocator) {
}

Result<void> ProjectLayout::Initialize(StringView projectRoot, StringView engineRoot) noexcept {
    if (projectRoot.IsEmpty() && engineRoot.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    String newEngine(*allocator_);
    String newEngineContent(*allocator_);
    String newEngineConfig(*allocator_);
    if (!engineRoot.IsEmpty()) {
        auto absolute = MakeAbsoluteRoot(*allocator_, engineRoot);
        if (!absolute) {
            return Result<void>::Failure(absolute.Error());
        }

        newEngine = Move(absolute.Value());
        if (auto made = MakeChild(newEngineContent, ChildPrefix(newEngine.View()), ContentName);
            !made) {
            return made;
        }

        if (auto made = MakeChild(newEngineConfig, ChildPrefix(newEngine.View()), ConfigName);
            !made) {
            return made;
        }
    }

    // 엔진 전용(빈 projectRoot)이면 Config·Intermediate·Saved가 엔진 디렉터리의 것이다(4.7절 1).
    String newRoot(*allocator_);
    String newGameContent(*allocator_);
    if (!projectRoot.IsEmpty()) {
        auto absolute = MakeAbsoluteRoot(*allocator_, projectRoot);
        if (!absolute) {
            return Result<void>::Failure(absolute.Error());
        }

        newRoot = Move(absolute.Value());
        if (auto made = MakeChild(newGameContent, ChildPrefix(newRoot.View()), ContentName);
            !made) {
            return made;
        }
    } else if (auto copied = newRoot.TryAssign(newEngine.View()); !copied) {
        return copied;
    }

    const StringView prefix = ChildPrefix(newRoot.View());
    String newConfig(*allocator_);
    String newIntermediate(*allocator_);
    String newSaved(*allocator_);
    String* const outs[] = {&newConfig, &newIntermediate, &newSaved};
    const StringView names[] = {ConfigName, IntermediateName, SavedName};
    for (usize index = 0; index < sizeof(names) / sizeof(names[0]); ++index) {
        if (auto made = MakeChild(*outs[index], prefix, names[index]); !made) {
            return made;
        }
    }

    root_ = Move(newRoot);
    engine_ = Move(newEngine);
    gameContent_ = Move(newGameContent);
    engineContent_ = Move(newEngineContent);
    engineConfig_ = Move(newEngineConfig);
    config_ = Move(newConfig);
    intermediate_ = Move(newIntermediate);
    saved_ = Move(newSaved);
    plugins_.Clear();
    return Result<void>::Success();
}

Result<void> ProjectLayout::MakePlugin(const PluginMountDesc& desc,
                                       PluginMount& out) const noexcept {
    const bool engineOwned = desc.owner == AssetMountOwner::Engine;
    // 엔진 전용 배치의 root_는 엔진 디렉터리이므로 프로젝트 유무는 Content로 본다.
    if (desc.directory.IsEmpty() ||
        !HasMount(engineOwned ? AssetMount::Engine : AssetMount::Game)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto valid = ValidateNameComponent(desc.name, *allocator_); !valid) {
        return valid;
    }

    StringBuilder<LayoutScratchBytes> key(*allocator_);
    if (auto made = TryMakeNameComponentKey(desc.name, key); !made) {
        return made;
    }

    if (key.View() == GameMountKey || key.View() == EngineMountKey) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 진단 폴더는 소유자 루트 기준이다. 루트 밖의 플러그인은 절대 경로로 적는다.
    const StringView prefix = ChildPrefix(engineOwned ? engine_.View() : root_.View());
    const bool inside = desc.directory.ByteCount() > prefix.ByteCount() + 1 &&
                        desc.directory.StartsWith(prefix, StringComparison::CaseSensitive) &&
                        desc.directory.Data()[prefix.ByteCount()] == '/';
    const StringView folder =
        inside ? desc.directory.SliceBytes(prefix.ByteCount() + 1,
                                           desc.directory.ByteCount() - prefix.ByteCount() - 1)
               : desc.directory;
    const StringView labelPieces[] = {inside && engineOwned ? EngineLabel : StringView(), folder,
                                      "/"};
    for (StringView piece : labelPieces) {
        if (auto appended = out.label.TryAppend(piece); !appended) {
            return appended;
        }
    }

    if (auto made = out.name.TryAppend("/"); !made) {
        return made;
    }

    if (auto made = out.name.TryAppend(desc.name); !made) {
        return made;
    }

    if (auto made = out.key.TryAssign(key.View()); !made) {
        return made;
    }

    if (auto made = MakeChild(out.content, ChildPrefix(desc.directory), ContentName); !made) {
        return made;
    }

    if (auto made = MakeChild(out.config, ChildPrefix(desc.directory), ConfigName); !made) {
        return made;
    }

    out.owner = desc.owner;
    out.gameFeature = desc.gameFeature;
    for (StringView dependency : desc.dependencies) {
        StringBuilder<LayoutScratchBytes> dependencyKey(*allocator_);
        if (auto made = TryMakeNameComponentKey(dependency, dependencyKey); !made) {
            return made;
        }

        String copied(*allocator_);
        if (auto made = copied.TryAssign(dependencyKey.View()); !made) {
            return made;
        }

        if (auto pushed = out.dependencies.TryPushBack(Move(copied)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> ProjectLayout::SetPlugins(Span<const PluginMountDesc> plugins) noexcept {
    if (root_.View().IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (plugins.Size() > MaxPluginMounts) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    Array<PluginMount> made(*allocator_);
    if (auto reserved = made.TryReserve(plugins.Size()); !reserved) {
        return reserved;
    }

    for (const PluginMountDesc& desc : plugins) {
        PluginMount plugin(*allocator_);
        if (auto built = MakePlugin(desc, plugin); !built) {
            return built;
        }

        (void)made.TryPushBack(Move(plugin));
    }

    algo::Sort(made.View(), [](const PluginMount& left, const PluginMount& right) noexcept {
        return StringView::CompareBytes(left.key.View(), right.key.View()) < 0;
    });
    for (usize index = 1; index < made.Size(); ++index) {
        if (made[index - 1].key.View() == made[index].key.View()) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    plugins_ = Move(made);
    return Result<void>::Success();
}

const ProjectLayout::PluginMount* ProjectLayout::FindPlugin(AssetMount mount) const noexcept {
    const usize index = AssetMountIndex(mount);
    const usize first = AssetMountIndex(AssetMount::FirstPlugin);
    return index >= first && index - first < plugins_.Size() ? &plugins_[index - first] : nullptr;
}

StringView ProjectLayout::ContentDirectory(AssetMount mount) const noexcept {
    if (mount == AssetMount::Game) {
        return gameContent_.View();
    }

    if (mount == AssetMount::Engine) {
        return engineContent_.View();
    }

    const PluginMount* plugin = FindPlugin(mount);
    return plugin != nullptr ? plugin->content.View() : StringView();
}

StringView ProjectLayout::MountConfigDirectory(AssetMount mount) const noexcept {
    if (mount == AssetMount::Game) {
        return HasMount(mount) ? config_.View() : StringView();
    }

    if (mount == AssetMount::Engine) {
        return engineConfig_.View();
    }

    const PluginMount* plugin = FindPlugin(mount);
    return plugin != nullptr ? plugin->config.View() : StringView();
}

StringView ProjectLayout::PluginDirectory(AssetMount mount) const noexcept {
    const PluginMount* plugin = FindPlugin(mount);
    if (plugin == nullptr) {
        return StringView();
    }

    const StringView content = plugin->content.View();
    return content.SliceBytes(0, content.ByteCount() - ContentName.ByteCount());
}

StringView ProjectLayout::MountName(AssetMount mount) const noexcept {
    if (mount == AssetMount::Game) {
        return GameMount;
    }

    if (mount == AssetMount::Engine) {
        return EngineMount;
    }

    const PluginMount* plugin = FindPlugin(mount);
    return plugin != nullptr ? plugin->name.View() : StringView();
}

StringView ProjectLayout::MountKey(AssetMount mount) const noexcept {
    if (mount == AssetMount::Game) {
        return GameMountKey;
    }

    if (mount == AssetMount::Engine) {
        return EngineMountKey;
    }

    const PluginMount* plugin = FindPlugin(mount);
    return plugin != nullptr ? plugin->key.View() : StringView();
}

StringView ProjectLayout::MountLabel(AssetMount mount) const noexcept {
    if (mount == AssetMount::Engine) {
        return EngineLabel;
    }

    const PluginMount* plugin = FindPlugin(mount);
    return plugin != nullptr ? plugin->label.View() : StringView();
}

AssetMountOwner ProjectLayout::MountOwner(AssetMount mount) const noexcept {
    if (mount == AssetMount::Engine) {
        return AssetMountOwner::Engine;
    }

    const PluginMount* plugin = FindPlugin(mount);
    return plugin != nullptr ? plugin->owner : AssetMountOwner::Project;
}

bool ProjectLayout::IsGameFeature(AssetMount mount) const noexcept {
    const PluginMount* plugin = FindPlugin(mount);
    return plugin != nullptr && plugin->gameFeature;
}

bool ProjectLayout::CanReference(AssetMount from, AssetMount to) const noexcept {
    if (!HasMount(from) || !HasMount(to)) {
        return false;
    }

    if (from == to) {
        return true;
    }

    if (from == AssetMount::Engine) {
        return false;
    }

    if (to == AssetMount::Engine) {
        return true;
    }

    const PluginMount* target = FindPlugin(to);
    if (from == AssetMount::Game) {
        return target != nullptr && !target->gameFeature;
    }

    if (target == nullptr) {
        return MountOwner(from) == AssetMountOwner::Project;
    }

    for (const String& dependency : FindPlugin(from)->dependencies) {
        if (dependency.View() == target->key.View()) {
            return true;
        }
    }

    return false;
}

AssetMount ProjectLayout::FindMount(StringView key) const noexcept {
    for (usize index = 0; index < MountCount(); ++index) {
        const AssetMount mount = AssetMountAt(index);
        if (HasMount(mount) && MountKey(mount) == key) {
            return mount;
        }
    }

    return AssetMount::None;
}

Result<AssetMount> ProjectLayout::ParseMount(StringView text) const noexcept {
    if (text.ByteCount() < 2 || text.Data()[0] != '/') {
        return Result<AssetMount>::Success(AssetMount::None);
    }

    StringBuilder<LayoutScratchBytes> key(*allocator_);
    if (auto made = TryMakeNameComponentKey(text.SliceBytes(1, text.ByteCount() - 1), key); !made) {
        return made.Error() == ErrorCode::InvalidArgument
                   ? Result<AssetMount>::Success(AssetMount::None)
                   : Result<AssetMount>::Failure(made.Error());
    }

    return Result<AssetMount>::Success(FindMount(key.View()));
}

Result<LogicalPath> ProjectLayout::ParsePath(StringView text,
                                             LogicalPathFailure* failure) const noexcept {
    auto parsed = ParseLogicalPath(*allocator_, text, failure);
    if (!parsed) {
        return parsed;
    }

    const AssetMount mount = MountOf(parsed.Value());
    if (mount == AssetMount::None) {
        if (failure != nullptr) {
            failure->error = LogicalPathError::UnknownMount;
        }

        return Result<LogicalPath>::Failure(ErrorCode::InvalidArgument);
    }

    const StringView name = MountName(mount);
    if (parsed.Value().Mount() == name) {
        return parsed;
    }

    // 같은 키의 마운트 철자로 다시 쓴다.
    StringBuilder<LayoutScratchBytes> spelled(*allocator_);
    const StringView pieces[] = {name, "/", parsed.Value().Relative()};
    if (auto appended = asset_database_detail::AppendAll(spelled, pieces); !appended) {
        return Result<LogicalPath>::Failure(appended.Error());
    }

    return ParseLogicalPath(*allocator_, spelled.View(), failure);
}

Result<void> ProjectLayout::TryMakeFilePath(const LogicalPath& path, String& out) const noexcept {
    const StringView content = ContentDirectory(MountOf(path));
    if (content.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize bytes =
        content.ByteCount() + 1 + path.Relative().ByteCount() + EditorPackageExtension.ByteCount();
    if (bytes + TemporaryFileSuffixBytes > MaxNativePathBytes()) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    String made(out.GetAllocator());
    const StringView pieces[] = {content, StringView("/"), path.Relative(), EditorPackageExtension};
    for (StringView piece : pieces) {
        if (auto appended = made.TryAppend(piece); !appended) {
            return appended;
        }
    }

    out = Move(made);
    return Result<void>::Success();
}

Result<LogicalPath> ProjectLayout::TryMakeLogicalPath(AssetMount mount, StringView contentRelative,
                                                      LogicalPathFailure* failure) const noexcept {
    if (failure != nullptr) {
        *failure = LogicalPathFailure{};
    }

    // 확장자는 ASCII 대소문자를 무시한다(UE FPackageName::IsAssetPackageExtension — 대소문자를
    // 무시하는 파일 시스템에서 "Hero.RASSET"도 같은 패키지 자리다. 실제 이름은 색인이 가진다).
    const usize extension = EditorPackageExtension.ByteCount();
    if (contentRelative.ByteCount() <= extension ||
        !contentRelative.EndsWith(EditorPackageExtension, StringComparison::IgnoreAsciiCase)) {
        return Result<LogicalPath>::Failure(ErrorCode::InvalidArgument);
    }

    return TryMakeFolderPath(
        mount, StringView(contentRelative.Data(), contentRelative.ByteCount() - extension),
        failure);
}

Result<LogicalPath> ProjectLayout::TryMakeFolderPath(AssetMount mount, StringView contentRelative,
                                                     LogicalPathFailure* failure) const noexcept {
    if (failure != nullptr) {
        *failure = LogicalPathFailure{};
    }

    if (!HasMount(mount)) {
        return Result<LogicalPath>::Failure(ErrorCode::InvalidArgument);
    }

    const StringView stem = contentRelative;
    StringBuilder<LayoutScratchBytes> text(*allocator_);
    const StringView pieces[] = {MountName(mount), "/", stem};
    if (auto appended = asset_database_detail::AppendAll(text, pieces); !appended) {
        return Result<LogicalPath>::Failure(appended.Error());
    }

    auto parsed = ParseLogicalPath(*allocator_, text.View(), failure);
    if (!parsed) {
        return parsed;
    }

    // 파싱은 마운트 뒤 철자를 NFC 정규화만 바꾼다. 바뀌었으면(비 NFC 파일 이름) byte 비교 파일
    // 시스템에서는 그 이름으로 같은 파일을 열 수 없다.
    if constexpr (!FileSystemNormalizesNames) {
        if (parsed.Value().Relative() != stem) {
            if (failure != nullptr) {
                failure->error = LogicalPathError::NotNfcOnDisk;
            }

            return Result<LogicalPath>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return parsed;
}

} // namespace rocks
