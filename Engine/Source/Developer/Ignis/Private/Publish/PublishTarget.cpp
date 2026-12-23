#include "PublishTarget.h"

#include "../IgnisAllocator.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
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

    if (entry == nullptr) {
        return {};
    }

    // Soft 의존에는 대상의 타입이 없어 어느 것이 조명 자료인지 알 수 없다. Level이 적어 둔 태그를
    // 본다.
    for (const PackageTag& tag : entry->tags) {
        if (tag.key.View() == LevelLightingDataTagKey) {
            auto id = TryParseGuid(tag.value.View());
            return id ? AssetId{id.Value()} : AssetId{};
        }
    }

    return {};
}

// data를 level이 아닌 Level도 쓰는지다. 이름을 바꾼 Level의 자료를 새 Level이 빼앗지 않게 한다.
Result<bool> IsUsedByAnotherLevel(EditorPackageSet& packages, AssetId data,
                                  AssetId level) noexcept {
    Array<const AssetIndexEntry*> users(detail::IgnisAllocator());
    if (auto listed = packages.Index()->Referencers(
            data, DependencyKindBit(PackageDependencyKind::Soft), users);
        !listed) {
        return Result<bool>::Failure(listed.Error());
    }

    for (const AssetIndexEntry* user : users) {
        if (!(user->id == level)) {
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

// 새 이름을 정하거나, 그 이름의 자료를 이어 쓴다.
Result<void> PickDataPath(EditorPackageSet& packages, PublishTarget& out) noexcept {
    Allocator& allocator = detail::IgnisAllocator();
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

        if (!used.Value()) {
            out.isLinked = out.data == found.Value()->id;
            return UseExisting(packages, *found.Value(), out);
        }
    }

    return Result<void>::Failure(ErrorCode::AlreadyExists);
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

Result<void> ListStaleTextures(const EditorPackageSet& packages, const PublishTarget& target,
                               Array<String>& out) noexcept {
    using namespace PublishTarget_cpp;
    Allocator& allocator = detail::IgnisAllocator();
    const AssetIndex& index = *packages.Index();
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
            const bool isLeftover = IsStale(index, entry) &&
                                    index.OrphanReason(entry) == AssetOrphanReason::OwnerMissing;
            return isLeftover ? AddPath(entry, out) : Result<void>::Success();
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
