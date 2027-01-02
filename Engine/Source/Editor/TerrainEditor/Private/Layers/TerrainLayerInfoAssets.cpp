// 편집기의 layer info 에셋 만들기와 찾기(Docs/Design/Terrain 8.10.4절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "TerrainLayerInfoAssets.h"
#include "TerrainLayerInfoNames.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/AssetEditing/AssetCreateInitializer.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/Layers/TerrainLayerInfo.generated.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/TerrainSettings.h>
#include <TerrainTools/World/TerrainLayerInfoTags.h>

namespace rocks {

namespace {

// 이름 하나에 해 보는 번호의 수다.
constexpr uint32 LayerInfoMaxNames = 1000;
constexpr usize LayerInfoPathBytes = 256;

bool LayerInfoIs(const AssetIndexEntry& entry) noexcept {
    return entry.type == GeneratedType<TerrainLayerInfo>::Id();
}

// 태그의 이름이다. 태그가 없으면 비어 있다(빈 이름은 태그로 남지 않는다).
StringView LayerInfoTagName(const AssetIndexEntry& entry) noexcept {
    for (const PackageTag& tag : entry.tags) {
        if (tag.key.View() == TerrainLayerInfoNameTag) {
            return tag.value.View();
        }
    }

    return {};
}

// 이름을 찾을 layer info 하나다. 에셋을 여는 동안 색인의 항목을 빌리지 않는다.
struct LayerInfoCandidate {
    AssetId id{};
    usize folderBytes = 0;
    // 태그의 이름이 맞다. 거짓이면 열어 봐야 안다.
    bool isNamed = false;
};

// path에서 마지막 이름을 뺀 길이다.
usize LayerInfoFolderBytes(StringView path) noexcept {
    usize count = path.ByteCount();
    while (count > 0 && path.Data()[count - 1] != '/') {
        --count;
    }

    return count;
}

} // namespace

Result<void> TerrainLayerInfoAssets::FindFreePath(StringView layerName, StringView folder,
                                                  String& out) const noexcept {
    StringBuilder<LayerInfoPathBytes> path(TerrainAllocator());
    editor::AssetOperationReport report(TerrainAllocator());
    for (uint32 number = 0; number < LayerInfoMaxNames; ++number) {
        path.Clear();
        path.Append(folder).Append("/");
        if (auto named = TerrainLayerInfoNames::AppendName(layerName, number, path); !named) {
            return named;
        }

        if (auto status = path.Status(); !status) {
            return status;
        }

        auto available = session_.IsPathAvailable(path.View(), report);
        if (!available) {
            return Result<void>::Failure(available.Error());
        }

        if (available.Value()) {
            return out.TryAssign(path.View());
        }
    }

    return Result<void>::Failure(ErrorCode::AlreadyExists);
}

StringView TerrainLayerInfoAssets::DefaultSource() const noexcept {
    const StringView source =
        settings_ != nullptr ? settings_->defaultLayerInfoObject.View() : StringView();
    if (source.IsEmpty()) {
        return {};
    }

    auto parsed = ParseLogicalPath(TerrainAllocator(), source);
    auto entry = parsed ? session_.Service().FindEntry(parsed.Value())
                        : Result<const AssetIndexEntry*>::Failure(parsed.Error());
    if (entry && LayerInfoIs(*entry.Value())) {
        return source;
    }

    Log::Warning(LogTerrainEditor,
                 "The default layer info object {Path} of the project settings is not a terrain "
                 "layer info ({Error}); the new layer info starts from the defaults",
                 source, ErrorCodeName(entry ? ErrorCode::InvalidArgument : entry.Error()));
    return {};
}

Result<AssetId> TerrainLayerInfoAssets::Create(StringView layerName,
                                               StringView folder) const noexcept {
    using Made = Result<AssetId>;
    String path(TerrainAllocator());
    if (auto free = FindFreePath(layerName, folder, path); !free) {
        Log::Error(LogTerrainEditor,
                   "The layer info of layer {Layer} has no usable path in {Folder}: {Error}",
                   layerName, folder, ErrorCodeName(free.Error()));
        return Made::Failure(free.Error());
    }

    return CreateAt(layerName, path.View());
}

Result<AssetId> TerrainLayerInfoAssets::CreateAt(StringView layerName,
                                                 StringView path) const noexcept {
    using Made = Result<AssetId>;
    // 쓰는 경로면 layer 이름과 함께 알린다.
    editor::AssetOperationReport free(TerrainAllocator());
    auto available = session_.IsPathAvailable(path, free);
    if (!available || !available.Value()) {
        const ErrorCode error = available ? ErrorCode::AlreadyExists : available.Error();
        Log::Error(LogTerrainEditor,
                   "The layer info of layer {Layer} cannot be made at {Path}: {Error}", layerName,
                   path, ErrorCodeName(error));
        return Made::Failure(error);
    }

    const StringView source = DefaultSource();
    const TerrainSettings fallback(TerrainAllocator());
    const struct {
        StringView layerName;
        StringView path;
        const TerrainSettings& settings;
        bool isCopy;
    } content{.layerName = layerName,
              .path = path,
              .settings = settings_ != nullptr ? *settings_ : fallback,
              .isCopy = !source.IsEmpty()};
    const auto fill = [&content](const editor::AssetCreateInitArgs& args) noexcept {
        ObjectRegistry& registry = args.packages.Registry();
        // 에셋의 이름은 패키지 집합의 pool로 저장된다. World의 pool과 다를 수 있다.
        NamePool* names = registry.Names();
        auto name = names != nullptr ? names->TryIntern(content.layerName)
                                     : Result<Name>::Failure(ErrorCode::NotReady);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        auto borrowed =
            registry.ResolveForWrite<TerrainLayerInfo>(registry.OwnerAccess(), args.object);
        auto layer = borrowed ? borrowed.Value().Get()
                              : Result<TerrainLayerInfo*>::Failure(borrowed.Error());
        if (!layer) {
            return Result<void>::Failure(layer.Error());
        }

        layer.Value()->layerName = name.Value();
        if (content.isCopy) {
            layer.Value()->ApplyCopiedLayerInfoDefaults(content.path);
        } else {
            layer.Value()->ApplyNewLayerInfoDefaults(content.settings, content.path);
        }

        return Result<void>::Success();
    };
    const auto init = editor::AssetCreateInitializer::CreateLambda(fill);
    editor::AssetOperationReport report(TerrainAllocator());
    const Result<void> created =
        content.isCopy ? session_.CreateAssetFrom(source, content.path, init, report,
                                                  editor::AssetNameChoice::Exact)
                       : session_.CreateAsset(content.path, GeneratedType<TerrainLayerInfo>::Id(),
                                              init, report, editor::AssetNameChoice::Exact);
    if (!created) {
        Log::Error(LogTerrainEditor, "The layer info {Path} could not be created: {Error} ({Why})",
                   content.path, ErrorCodeName(created.Error()),
                   AssetDiagnosticName(report.diagnostic.code));
        return Made::Failure(created.Error());
    }

    return Made::Success(report.id);
}

Result<AssetId> TerrainLayerInfoAssets::Find(StringView layerName,
                                             StringView folder) const noexcept {
    using Found = Result<AssetId>;
    Array<const AssetIndexEntry*> entries(TerrainAllocator());
    if (auto listed = session_.Service().Index().ListUnder(folder, true, entries); !listed) {
        return Found::Failure(listed.Error());
    }

    Array<LayerInfoCandidate> candidates(TerrainAllocator());
    for (const AssetIndexEntry* entry : entries) {
        if (entry->duplicateId || entry->id == EngineTerrainHoleLayerId || !LayerInfoIs(*entry)) {
            continue;
        }

        const StringView name = LayerInfoTagName(*entry);
        const bool isNamed = EqualsIgnoringAsciiCase(name, layerName);
        if (!isNamed && !name.IsEmpty()) {
            continue;
        }

        if (auto kept =
                candidates.TryPushBack({.id = entry->id,
                                        .folderBytes = LayerInfoFolderBytes(entry->path.View()),
                                        .isNamed = isNamed});
            !kept) {
            return Found::Failure(kept.Error());
        }
    }

    const LayerInfoCandidate* nearest = nullptr;
    for (const LayerInfoCandidate& candidate : candidates) {
        if (nearest != nullptr && candidate.folderBytes >= nearest->folderBytes) {
            continue;
        }

        if (!candidate.isNamed) {
            // 읽지 못하는 에셋 하나가 나머지를 찾는 것을 막지 않는다.
            auto isNamed = ReadIsNamed(candidate.id, layerName);
            if (!isNamed) {
                Log::Warning(LogTerrainEditor,
                             "The layer name of layer info {Asset} could not be read: {Error}",
                             candidate.id, ErrorCodeName(isNamed.Error()));
            }

            if (!isNamed || !isNamed.Value()) {
                continue;
            }
        }

        nearest = &candidate;
    }

    return Found::Success(nearest != nullptr ? nearest->id : AssetId{});
}

Result<AssetId> TerrainLayerInfoAssets::FindOrCreate(StringView layerName, StringView folder,
                                                     bool createsMissing) const noexcept {
    auto found = Find(layerName, folder);
    if (!found) {
        Log::Error(LogTerrainEditor,
                   "The layer info of layer {Layer} could not be looked up in {Folder}: {Error}",
                   layerName, folder, ErrorCodeName(found.Error()));
        return found;
    }

    return found.Value().IsNull() && createsMissing ? Create(layerName, folder) : Move(found);
}

bool TerrainLayerInfoAssets::Exists(const AssetId& asset) const noexcept {
    auto entry = session_.Service().Index().FindById(asset);
    return entry || entry.Error() != ErrorCode::NotFound;
}

Result<bool> TerrainLayerInfoAssets::IsNamed(const AssetId& asset,
                                             StringView layerName) const noexcept {
    auto entry = session_.Service().Index().FindById(asset);
    if (!entry) {
        return Result<bool>::Failure(entry.Error());
    }

    if (!LayerInfoIs(*entry.Value())) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    const StringView name = LayerInfoTagName(*entry.Value());
    return name.IsEmpty() ? ReadIsNamed(asset, layerName)
                          : Result<bool>::Success(EqualsIgnoringAsciiCase(name, layerName));
}

Result<void> TerrainLayerInfoAssets::ReadName(const AssetId& asset, String& out) const noexcept {
    auto entry = session_.Service().Index().FindById(asset);
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    if (!LayerInfoIs(*entry.Value())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const StringView name = LayerInfoTagName(*entry.Value());
    const StringView path = entry.Value()->path.View();
    const usize folder = LayerInfoFolderBytes(path);
    return out.TryAssign(name.IsEmpty() ? path.SliceBytes(folder, path.ByteCount() - folder)
                                        : name);
}

Result<bool> TerrainLayerInfoAssets::ReadIsNamed(const AssetId& asset,
                                                 StringView layerName) const noexcept {
    using Read = Result<bool>;
    EditorPackageSet& packages = session_.Packages();
    ObjectRegistry& registry = packages.Registry();
    NamePool* names = registry.Names();
    auto package = packages.Open(asset);
    if (!package || names == nullptr) {
        return Read::Failure(package ? ErrorCode::NotReady : package.Error());
    }

    // 대표 에셋은 이름이 빈 자식이다.
    auto object = registry.FindChild(packages.Access(), package.Value(), StringView());
    if (!object) {
        return Read::Failure(object.Error());
    }

    auto borrowed = registry.Resolve<TerrainLayerInfo>(packages.Access(), object.Value());
    auto layer =
        borrowed ? borrowed.Value().Get() : Result<TerrainLayerInfo*>::Failure(borrowed.Error());
    if (!layer) {
        return Read::Failure(layer.Error());
    }

    if (layer.Value()->layerName.IsNone()) {
        return Read::Success(false);
    }

    auto lease = names->Acquire(layer.Value()->layerName);
    return lease ? Read::Success(EqualsIgnoringAsciiCase(lease.Value().View(), layerName))
                 : Read::Failure(lease.Error());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
