#include "PublishTarget.h"

#include "../IgnisAllocator.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetDatabase/ProjectLayout.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Guid.h>
#include <Core/Text/StringBuilder.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAsset.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <Object/ObjectRegistry.h>
#include <StaticLighting/LevelLightingData.generated.h>
#include <StaticLighting/Lightmap/LightmapTextureSettings.h>
#include <Texture/Texture.generated.h>

namespace rocks::bake_publish {

namespace PublishTarget_cpp {

namespace {

// `<레벨>_LightingData` 뒤에 붙여 보는 번호의 상한이다. 다른 에셋이 이만큼 이름을 막고 있으면
// 그만둔다.
constexpr uint32 MaxDataNames = 100;
constexpr char NoLetter = '\0';

bool IsLightingData(const AssetIndexEntry& entry) noexcept {
    return entry.type == GeneratedType<LevelLightingData>::Id();
}

// Level 파일에 적힌 연결이다. Soft 의존에는 대상의 타입이 없어 어느 것이 조명 자료인지 알 수
// 없으므로 Level이 적어 둔 태그를 본다. 태그가 없거나 읽을 수 없으면 null이다.
const PackageTag* FindLinkTag(const AssetIndexEntry& entry) noexcept {
    for (const PackageTag& tag : entry.tags) {
        if (tag.key.View() == LevelLightingDataTagKey) {
            return &tag;
        }
    }

    return nullptr;
}

AssetId TaggedData(const PackageTag* tag) noexcept {
    if (tag == nullptr) {
        return {};
    }

    auto id = TryParseGuid(tag->value.View());
    return id ? AssetId{id.Value()} : AssetId{};
}

// Level이 가리키는 자료다. 열려 있으면 저장하지 않은 값을 본다. 없으면 빈 id다.
AssetId LinkedData(EditorPackageSet& packages, AssetId level,
                   const AssetIndexEntry* entry) noexcept {
    if (const EditorPackageInfo* info = packages.Find(level)) {
        ObjectRegistry& registry = packages.Registry();
        const ObjectAccessContext access = packages.Access();
        auto object = registry.FindChild(access, info->package, "");
        if (!object) {
            return {};
        }

        auto resolved = registry.Resolve<LevelAsset>(access, object.Value());
        if (!resolved) {
            return {};
        }

        auto value = resolved.Value().Get();
        return value ? value.Value()->lightingData.asset : AssetId{};
    }

    return entry == nullptr ? AssetId{} : TaggedData(FindLinkTag(*entry));
}

// data를 level이 아닌 Level도 쓰는지다. 연결이 무엇인지 읽을 수 없는 Level은 쓰는 것으로 본다.
Result<bool> IsUsedByAnotherLevel(EditorPackageSet& packages, AssetId data,
                                  AssetId level) noexcept {
    Array<const AssetIndexEntry*> users(detail::IgnisAllocator());
    if (auto listed = packages.Index()->Referencers(
            data, DependencyKindBit(PackageDependencyKind::Soft), users);
        !listed) {
        return Result<bool>::Failure(listed.Error());
    }

    for (const AssetIndexEntry* user : users) {
        if (user->id == level || !(user->type == GeneratedType<LevelAsset>::Id())) {
            continue;
        }

        const AssetId linked = TaggedData(FindLinkTag(*user));
        if (linked.IsNull() || linked == data) {
            return Result<bool>::Success(true);
        }
    }

    for (usize index = 0; index < packages.Count(); ++index) {
        const AssetId open = packages.At(index).id;
        if (!(open == level) && LinkedData(packages, open, nullptr) == data) {
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

Result<void> UseExisting(const EditorPackageSet& packages, const AssetIndexEntry& entry,
                         PublishTarget& out) noexcept {
    out.data = entry.id;
    out.isNewData = false;
    if (auto assigned = out.dataPath.TryAssign(entry.path.View()); !assigned) {
        return assigned;
    }

    return entry.readOnly || packages.ProtectsMount(entry.mount)
               ? Result<void>::Failure(ErrorCode::PermissionDenied)
               : Result<void>::Success();
}

// 라이트맵 텍스처 경로의 끝 글자다. prefix 뒤가 `<종류><번호>_<글자>` 꼴이 아니면 NoLetter다.
char TextureLetter(StringView path, StringView prefix) noexcept {
    if (!path.StartsWith(prefix)) {
        return NoLetter;
    }

    StringView rest(path.Data() + prefix.ByteCount(), path.ByteCount() - prefix.ByteCount());
    constexpr LightmapTextureKind Kinds[] = {
        LightmapTextureKind::HqCoefficients, LightmapTextureKind::LqCoefficients,
        LightmapTextureKind::SkyOcclusion, LightmapTextureKind::StaticShadow};
    for (const LightmapTextureKind kind : Kinds) {
        const StringView name = LightmapTextureKindName(kind);
        if (!rest.StartsWith(name)) {
            continue;
        }

        usize at = name.ByteCount();
        const usize digits = at;
        while (at < rest.ByteCount() && rest.Data()[at] >= '0' && rest.Data()[at] <= '9') {
            ++at;
        }

        if (at == digits || at + 2 != rest.ByteCount() || rest.Data()[at] != '_') {
            return NoLetter;
        }

        const char letter = rest.Data()[at + 1];
        return letter >= FirstTextureLetter && letter <= LastTextureLetter ? letter : NoLetter;
    }

    return NoLetter;
}

// target의 자료와 같은 폴더에서 라이트맵 텍스처 이름을 쓰는 에셋마다 visit(항목, 글자)를 부른다.
template <class Visit>
Result<void> ForEachTextureName(const AssetIndex& index, const PublishTarget& target,
                                Visit&& visit) noexcept {
    Allocator& allocator = detail::IgnisAllocator();
    auto path = ParseLogicalPath(allocator, target.dataPath.View());
    auto prefix = TryFormat(allocator, "{}_", target.dataPath.View());
    if (!path || !prefix) {
        return Result<void>::Failure(path ? prefix.Error() : path.Error());
    }

    Array<const AssetIndexEntry*> entries(allocator);
    if (auto listed = index.ListUnder(path.Value().Directory(), false, entries); !listed) {
        return listed;
    }

    for (const AssetIndexEntry* entry : entries) {
        const char letter = TextureLetter(entry->path.View(), prefix.Value().View());
        if (letter == NoLetter) {
            continue;
        }

        if (auto visited = visit(*entry, letter); !visited) {
            return visited;
        }
    }

    return Result<void>::Success();
}

// 진단이 색인에 든 파일의 것인지다. id나 경로가 겹친 파일도 저마다 항목이 있다. 읽지 못한 파일의
// id를 다른 파일이 쓰고 있을 수 있으므로 파일 이름까지 본다.
bool IsOfReadFile(const AssetIndex& index, const AssetIndexDiagnostic& diagnostic) noexcept {
    if (diagnostic.code == AssetDiagnosticCode::DuplicateAssetId ||
        diagnostic.code == AssetDiagnosticCode::DuplicatePath) {
        return true;
    }

    if (diagnostic.asset.IsNull()) {
        return false;
    }

    auto entry = index.FindById(diagnostic.asset);
    return entry && entry.Value()->mount == diagnostic.mount &&
           entry.Value()->fileName.View() == diagnostic.fileName.View();
}

// 색인이 Content의 파일을 모두 읽었는지다. 읽지 못한 파일은 어떤 자료를 가리키는 Level인지 알 수
// 없다.
bool IsEveryFileRead(const AssetIndex& index) noexcept {
    for (const AssetIndexDiagnostic& diagnostic : index.Diagnostics()) {
        if (!IsOfReadFile(index, diagnostic)) {
            return false;
        }
    }

    return true;
}

// dataPath가 이 Level의 이름으로 만든 자료의 경로(`<레벨>_LightingData`와 그 뒤의 번호)인지다.
bool IsOwnDataName(StringView levelPath, StringView dataPath) noexcept {
    constexpr StringView Suffix = "_LightingData";
    const usize numberAt = levelPath.ByteCount() + Suffix.ByteCount();
    if (dataPath.ByteCount() < numberAt || !dataPath.StartsWith(levelPath) ||
        dataPath.SliceBytes(levelPath.ByteCount(), Suffix.ByteCount()) != Suffix) {
        return false;
    }

    for (usize at = numberAt; at < dataPath.ByteCount(); ++at) {
        if (dataPath.Data()[at] < '0' || dataPath.Data()[at] > '9') {
            return false;
        }
    }

    return true;
}

// 텍스처를 만든 자료가 지금 없을 뿐이고 다른 Level의 것일 수 있는지다. 파일을 아직 받지 못했거나
// 읽지 못했을 뿐이므로 지우면 안 된다. isComplete는 IsEveryFileRead의 값이다.
Result<bool> IsOfMissingSharedData(EditorPackageSet& packages, const AssetIndexEntry& texture,
                                   const PublishTarget& target, bool isComplete) noexcept {
    const AssetId owner = texture.importRecord.owner;
    if (!texture.importRecord.present || owner == target.data) {
        return Result<bool>::Success(false);
    }

    auto entry = packages.Index()->FindById(owner);
    if (entry || entry.Error() != ErrorCode::NotFound) {
        return Result<bool>::Success(false);
    }

    return isComplete ? IsUsedByAnotherLevel(packages, owner, target.level)
                      : Result<bool>::Success(true);
}

// out.dataPath가 지금 없을 뿐인 다른 Level의 자료 이름인지다. 남아 있는 텍스처로 안다.
Result<bool> IsNameOfMissingData(EditorPackageSet& packages, const PublishTarget& out,
                                 bool isComplete) noexcept {
    bool isTaken = false;
    auto visited = ForEachTextureName(
        *packages.Index(), out, [&](const AssetIndexEntry& entry, char) noexcept -> Result<void> {
            auto shared = IsOfMissingSharedData(packages, entry, out, isComplete);
            if (!shared) {
                return Result<void>::Failure(shared.Error());
            }

            isTaken = isTaken || shared.Value();
            return Result<void>::Success();
        });
    return visited ? Result<bool>::Success(isTaken) : Result<bool>::Failure(visited.Error());
}

// 색인에 없는 path를 읽지 못한 파일이나 저장하지 않은 에셋이 차지했는지다.
Result<bool> IsPathOccupied(const EditorPackageSet& packages, const LogicalPath& path) noexcept {
    Allocator& allocator = detail::IgnisAllocator();
    String file(allocator);
    if (auto made = packages.Index()->Layout().TryMakeFilePath(path, file); !made) {
        return Result<bool>::Failure(made.Error());
    }

    platform::FileInfo info;
    if (packages.Files().Stat(file.View().Data(), file.View().ByteCount(), info)) {
        return Result<bool>::Success(true);
    }

    for (usize index = 0; index < packages.Count(); ++index) {
        auto open = ParseLogicalPath(allocator, packages.At(index).logicalPath.View());
        if (!open && open.Error() == ErrorCode::OutOfMemory) {
            return Result<bool>::Failure(open.Error());
        }

        if (open && open.Value().Key() == path.Key()) {
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

// level이 linked를 자기 자료로 이어 써도 되는지다(Docs/Design/Ignis 14.16.1절 "함께 가리키는
// 자료"). 아니면 덮거나 지울 때 다른 Level의 조명을 잃는다.
Result<bool> IsOwnData(EditorPackageSet& packages, AssetId linked, AssetId level,
                       StringView levelPath) noexcept {
    const AssetIndex& index = *packages.Index();
    auto used = IsUsedByAnotherLevel(packages, linked, level);
    if (!used || used.Value()) {
        return used ? Result<bool>::Success(false) : Result<bool>::Failure(used.Error());
    }

    if (IsEveryFileRead(index)) {
        return Result<bool>::Success(true);
    }

    auto entry = index.FindById(linked);
    if (entry) {
        return Result<bool>::Success(IsOwnDataName(levelPath, entry.Value()->path.View()));
    }

    // 열어 둔 자료의 파일이 사라졌으면 열린 것의 이름을 본다.
    const EditorPackageInfo* open = packages.Find(linked);
    return Result<bool>::Success(open != nullptr &&
                                 IsOwnDataName(levelPath, open->logicalPath.View()));
}

// 새 이름을 정하거나, 그 이름의 자료를 이어 쓴다.
Result<void> PickDataPath(EditorPackageSet& packages, PublishTarget& out) noexcept {
    Allocator& allocator = detail::IgnisAllocator();
    const bool isComplete = IsEveryFileRead(*packages.Index());
    for (uint32 number = 1; number <= MaxDataNames; ++number) {
        auto text = number == 1
                        ? TryFormat(allocator, "{}_LightingData", out.levelPath.View())
                        : TryFormat(allocator, "{}_LightingData{}", out.levelPath.View(), number);
        if (!text) {
            return Result<void>::Failure(text.Error());
        }

        if (auto assigned = out.dataPath.TryAssign(text.Value().View()); !assigned) {
            return assigned;
        }

        auto path = ParseLogicalPath(allocator, text.Value().View());
        if (!path) {
            return Result<void>::Failure(path.Error());
        }

        auto found = packages.Index()->FindByPath(path.Value());
        if (!found) {
            if (found.Error() != ErrorCode::NotFound) {
                return Result<void>::Failure(found.Error());
            }

            auto taken = IsPathOccupied(packages, path.Value());
            if (taken && !taken.Value()) {
                taken = IsNameOfMissingData(packages, out, isComplete);
            }

            if (!taken) {
                return Result<void>::Failure(taken.Error());
            }

            if (taken.Value()) {
                continue;
            }

            out.isNewData = true;
            return Result<void>::Success();
        }

        if (!IsLightingData(*found.Value())) {
            continue;
        }

        auto used = IsUsedByAnotherLevel(packages, found.Value()->id, out.level);
        if (!used) {
            return Result<void>::Failure(used.Error());
        }

        // 읽지 못한 Level이 쓰는 자료일 수도 있다.
        if (!used.Value() && (out.data == found.Value()->id || isComplete)) {
            out.isLinked = out.data == found.Value()->id;
            return UseExisting(packages, *found.Value(), out);
        }
    }

    return Result<void>::Failure(ErrorCode::AlreadyExists);
}

bool IsStale(const AssetIndex& index, const AssetIndexEntry& entry) noexcept {
    if (!(entry.type == GeneratedType<Texture2D>::Id())) {
        return false;
    }

    const AssetOrphanReason reason = index.OrphanReason(entry);
    return reason == AssetOrphanReason::OwnerMissing ||
           reason == AssetOrphanReason::OwnerNotImporter || reason == AssetOrphanReason::NotListed;
}

Result<void> AddPath(const AssetIndexEntry& entry, Array<String>& out) noexcept {
    for (const String& path : out) {
        if (path.View() == entry.path.View()) {
            return Result<void>::Success();
        }
    }

    String path(out.GetAllocator());
    if (auto assigned = path.TryAssign(entry.path.View()); !assigned) {
        return assigned;
    }

    return out.TryPushBack(Move(path));
}

} // namespace

} // namespace PublishTarget_cpp

AssetId FindLinkedData(EditorPackageSet& packages, AssetId level) noexcept {
    auto entry = packages.Index()->FindById(level);
    return PublishTarget_cpp::LinkedData(packages, level, entry ? entry.Value() : nullptr);
}

Result<void> ResolvePublishTarget(EditorPackageSet& packages, AssetId level,
                                  PublishTarget& out) noexcept {
    using namespace PublishTarget_cpp;
    const AssetIndex& index = *packages.Index();
    out.level = level;
    auto found = index.FindById(level);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    const AssetIndexEntry& entry = *found.Value();
    if (auto assigned = out.levelPath.TryAssign(entry.path.View()); !assigned) {
        return assigned;
    }

    if (packages.ProtectsMount(entry.mount)) {
        return Result<void>::Failure(ErrorCode::PermissionDenied);
    }

    const AssetId linked = LinkedData(packages, level, &entry);
    if (!linked.IsNull()) {
        auto own = IsOwnData(packages, linked, level, out.levelPath.View());
        if (!own) {
            return Result<void>::Failure(own.Error());
        }

        out.isShared = !own.Value();
    }

    if (!linked.IsNull() && !out.isShared) {
        auto data = index.FindById(linked);
        if (data && IsLightingData(*data.Value())) {
            out.isLinked = true;
            return UseExisting(packages, *data.Value(), out);
        }

        if (!data && data.Error() != ErrorCode::NotFound) {
            return Result<void>::Failure(data.Error());
        }

        // 열어 둔 자료의 파일이 사라졌으면 열린 것을 다시 저장한다.
        const EditorPackageInfo* open = data ? nullptr : packages.Find(linked);
        if (open != nullptr) {
            out.data = linked;
            out.isLinked = true;
            if (auto assigned = out.dataPath.TryAssign(open->logicalPath.View()); !assigned) {
                return assigned;
            }

            return open->readOnly || open->writeProtected
                       ? Result<void>::Failure(ErrorCode::PermissionDenied)
                       : Result<void>::Success();
        }

        // 자료 파일만 사라졌으면 같은 id로 다시 만들어 Level을 바꾸지 않는다.
        if (!data) {
            out.data = linked;
            out.isLinked = true;
        }
    }

    if (auto picked = PickDataPath(packages, out); !picked) {
        return picked;
    }

    if (!out.isLinked && entry.readOnly) {
        return Result<void>::Failure(ErrorCode::PermissionDenied);
    }

    if (out.isNewData && !out.isLinked) {
        auto id = AssetId::TryNew();
        if (!id) {
            return Result<void>::Failure(id.Error());
        }

        out.data = id.Value();
    }

    return Result<void>::Success();
}

Result<void> ListStaleTextures(EditorPackageSet& packages, const PublishTarget& target,
                               Array<String>& out) noexcept {
    using namespace PublishTarget_cpp;
    Allocator& allocator = detail::IgnisAllocator();
    const AssetIndex& index = *packages.Index();
    const bool isComplete = IsEveryFileRead(index);
    Array<const AssetIndexEntry*> entries(allocator);
    if (auto listed = index.FindByOwner(target.data, entries); !listed) {
        return listed;
    }

    for (const AssetIndexEntry* entry : entries) {
        if (IsStale(index, *entry)) {
            if (auto added = AddPath(*entry, out); !added) {
                return added;
            }
        }
    }

    // 첫 게시가 확정 앞에서 멈췄으면 텍스처의 소유자 id를 다시 알 수 없다. 이름으로 찾는다.
    return ForEachTextureName(
        index, target, [&](const AssetIndexEntry& entry, char) noexcept -> Result<void> {
            if (!IsStale(index, entry) ||
                index.OrphanReason(entry) != AssetOrphanReason::OwnerMissing) {
                return Result<void>::Success();
            }

            auto shared = IsOfMissingSharedData(packages, entry, target, isComplete);
            if (!shared) {
                return Result<void>::Failure(shared.Error());
            }

            return shared.Value() ? Result<void>::Success() : AddPath(entry, out);
        });
}

Result<char> PickTextureLetter(const EditorPackageSet& packages,
                               const PublishTarget& target) noexcept {
    using namespace PublishTarget_cpp;
    bool isTaken[LastTextureLetter - FirstTextureLetter + 1] = {};
    // 지금 쓰는 것뿐 아니라 지우지 못한 것과 복제된 것도 이름을 차지한다.
    auto listed = ForEachTextureName(*packages.Index(), target,
                                     [&](const AssetIndexEntry&, char letter) noexcept {
                                         isTaken[letter - FirstTextureLetter] = true;
                                         return Result<void>::Success();
                                     });
    if (!listed) {
        return Result<char>::Failure(listed.Error());
    }

    for (usize index = 0; index < sizeof(isTaken); ++index) {
        if (!isTaken[index]) {
            return Result<char>::Success(static_cast<char>(FirstTextureLetter + index));
        }
    }

    return Result<char>::Failure(ErrorCode::AlreadyExists);
}

} // namespace rocks::bake_publish
