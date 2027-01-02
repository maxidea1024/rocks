#include <HlodBuild/HlodPublishTarget.h>

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Guid.h>
#include <Core/Text/StringBuilder.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAsset.h>
#include <LevelAssets/LevelHlodData.generated.h>
#include <LevelAssets/LevelHlodData.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

namespace {

constexpr StringView DataSuffix = "_HlodData";
constexpr StringView FolderSuffix = "_Hlod";
// `<레벨>_HlodData` 뒤에 붙여 보는 번호의 상한이다. 다른 에셋이 이만큼 이름을 막고 있으면 그만둔다.
constexpr uint32 MaxDataNames = 100;

// 레벨이 가리키는 자료다. 열려 있으면 저장하지 않은 값을 본다.
AssetId LinkedData(EditorPackageSet& packages, const AssetIndexEntry& level) noexcept {
    if (const EditorPackageInfo* open = packages.Find(level.id)) {
        ObjectRegistry& registry = packages.Registry();
        const ObjectAccessContext access = packages.Access();
        auto object = registry.FindChild(access, open->package, "");
        if (!object) {
            return {};
        }

        auto resolved = registry.Resolve<LevelAsset>(access, object.Value());
        if (!resolved) {
            return {};
        }

        auto value = resolved.Value().Get();
        return value ? value.Value()->hlodData.asset : AssetId{};
    }

    for (const PackageTag& tag : level.tags) {
        if (tag.key.View() == LevelHlodDataTagKey) {
            auto id = TryParseGuid(tag.value.View());
            return id ? AssetId{id.Value()} : AssetId{};
        }
    }

    return {};
}

// 색인에 없는 자료가 읽지 못한 파일일 수 있는지 본다. 빈 자료를 새로 쓰면 게시된 에셋이 지워진다.
Result<void> CheckUnreadFiles(Allocator& allocator, const AssetIndex& index,
                              HlodPublishTarget& out) noexcept {
    Array<const AssetIndexEntry*> owned(allocator);
    if (auto listed = index.FindByOwner(out.data, owned); !listed) {
        return listed;
    }

    // 자료를 만든 적이 없으면 읽지 못한 파일이 자료일 수 없다.
    const bool mayExist = out.isLinked || !owned.IsEmpty();
    for (const AssetIndexDiagnostic& diagnostic : index.Diagnostics()) {
        const bool isData = diagnostic.asset == out.data;
        if (!isData && !(mayExist && diagnostic.asset.IsNull())) {
            continue;
        }

        if (!index.IsOfUnreadFile(diagnostic)) {
            continue;
        }

        String file(allocator);
        if (auto copied = file.TryAssign(diagnostic.fileName.View()); !copied) {
            return copied;
        }

        if (auto added = out.unreadFiles.TryPushBack(Move(file)); !added) {
            return added;
        }
    }

    return out.unreadFiles.IsEmpty() ? Result<void>::Success()
                                     : Result<void>::Failure(ErrorCode::CorruptData);
}

// 자료의 이름에서 폴더를 만든다: `Foo_HlodData2`면 `Foo_Hlod2`다. 사람이 자료의 이름을 바꿨으면 그
// 이름 뒤에 붙인다.
Result<void> AssignFolder(HlodPublishTarget& out) noexcept {
    const StringView path = out.dataPath.View();
    usize numberAt = path.ByteCount();
    while (numberAt > 0 && path.Data()[numberAt - 1] >= '0' && path.Data()[numberAt - 1] <= '9') {
        --numberAt;
    }

    const bool hasSuffix = path.SliceBytes(0, numberAt).EndsWith(DataSuffix);
    const usize stem = hasSuffix ? numberAt - DataSuffix.ByteCount() : path.ByteCount();
    const StringView number =
        hasSuffix ? path.SliceBytes(numberAt, path.ByteCount() - numberAt) : StringView();
    auto folder = TryFormat(out.folder.GetAllocator(), "{}{}{}", path.SliceBytes(0, stem),
                            FolderSuffix, number);
    if (!folder) {
        return Result<void>::Failure(folder.Error());
    }

    out.folder = Move(folder.Value());
    return Result<void>::Success();
}

Result<void> PickDataPath(Allocator& allocator, const EditorPackageSet& packages,
                          HlodPublishTarget& out) noexcept {
    for (uint32 number = 1; number <= MaxDataNames; ++number) {
        auto text = number == 1
                        ? TryFormat(allocator, "{}{}", out.levelPath.View(), DataSuffix)
                        : TryFormat(allocator, "{}{}{}", out.levelPath.View(), DataSuffix, number);
        if (!text) {
            return Result<void>::Failure(text.Error());
        }

        auto path = ParseLogicalPath(allocator, text.Value().View());
        if (!path) {
            return Result<void>::Failure(path.Error());
        }

        auto taken = packages.IsPathOccupied(path.Value());
        if (!taken) {
            return Result<void>::Failure(taken.Error());
        }

        if (!taken.Value()) {
            return out.dataPath.TryAssign(path.Value().Text());
        }
    }

    return Result<void>::Failure(ErrorCode::AlreadyExists);
}

} // namespace

Result<void> ResolveHlodPublishTarget(Allocator& allocator, EditorPackageSet& packages,
                                      AssetId level, HlodPublishTarget& out) noexcept {
    const AssetIndex& index = *packages.Index();
    out.level = level;
    out.data = LevelHlodDataId(level);
    out.isNewData = false;
    out.unreadFiles.Clear();
    auto entry = index.FindById(level);
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    if (auto assigned = out.levelPath.TryAssign(entry.Value()->path.View()); !assigned) {
        return assigned;
    }

    if (packages.ProtectsMount(entry.Value()->mount)) {
        return Result<void>::Failure(ErrorCode::PermissionDenied);
    }

    out.isLinked = LinkedData(packages, *entry.Value()) == out.data;
    // 이을 때만 레벨의 파일을 고친다.
    if (!out.isLinked && entry.Value()->readOnly) {
        return Result<void>::Failure(ErrorCode::PermissionDenied);
    }

    auto data = index.FindById(out.data);
    if (data) {
        if (!(data.Value()->type == GeneratedType<LevelHlodData>::Id())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (data.Value()->readOnly || packages.ProtectsMount(data.Value()->mount)) {
            return Result<void>::Failure(ErrorCode::PermissionDenied);
        }

        auto assigned = out.dataPath.TryAssign(data.Value()->path.View());
        return assigned ? AssignFolder(out) : Move(assigned);
    }

    if (data.Error() != ErrorCode::NotFound) {
        return Result<void>::Failure(data.Error());
    }

    out.isNewData = true;
    if (auto checked = CheckUnreadFiles(allocator, index, out); !checked) {
        return checked;
    }

    auto picked = PickDataPath(allocator, packages, out);
    return picked ? AssignFolder(out) : Move(picked);
}

Result<String> PickHlodAssetPath(Allocator& allocator, const EditorPackageSet& packages,
                                 StringView folder, StringView stem) noexcept {
    for (char letter = 'A'; letter <= 'Z'; ++letter) {
        auto text = TryFormat(allocator, "{}/{}_{}", folder, stem, StringView(&letter, 1));
        if (!text) {
            return text;
        }

        auto path = ParseLogicalPath(allocator, text.Value().View());
        if (!path) {
            return Result<String>::Failure(path.Error());
        }

        auto taken = packages.IsPathOccupied(path.Value());
        if (!taken) {
            return Result<String>::Failure(taken.Error());
        }

        if (!taken.Value()) {
            return text;
        }
    }

    return Result<String>::Failure(ErrorCode::AlreadyExists);
}

} // namespace rocks
