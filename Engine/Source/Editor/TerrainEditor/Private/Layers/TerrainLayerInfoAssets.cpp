// 편집기의 layer info 에셋 만들기와 찾기(Docs/Design/Terrain 8.10.4절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "TerrainLayerInfoAssets.h"
#include "TerrainLayerInfoNames.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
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

bool LayerInfoHasName(const AssetIndexEntry& entry, StringView layerName) noexcept {
    for (const PackageTag& tag : entry.tags) {
        if (tag.key.View() == TerrainLayerInfoNameTag) {
            return EqualsIgnoringAsciiCase(tag.value.View(), layerName);
        }
    }

    return false;
}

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
    auto entry = parsed ? session_.Service().Index().FindByPath(parsed.Value())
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

    const StringView source = DefaultSource();
    const TerrainSettings fallback(TerrainAllocator());
    const struct {
        StringView layerName;
        StringView path;
        const TerrainSettings& settings;
        bool isCopy;
    } content{.layerName = layerName,
              .path = path.View(),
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
        content.isCopy ? session_.CreateAssetFrom(source, content.path, init, report)
                       : session_.CreateAsset(content.path, GeneratedType<TerrainLayerInfo>::Id(),
                                              init, report);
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

    const AssetIndexEntry* nearest = nullptr;
    for (const AssetIndexEntry* entry : entries) {
        if (entry->duplicateId || entry->id == EngineTerrainHoleLayerId || !LayerInfoIs(*entry) ||
            !LayerInfoHasName(*entry, layerName)) {
            continue;
        }

        if (nearest == nullptr ||
            LayerInfoFolderBytes(entry->path.View()) < LayerInfoFolderBytes(nearest->path.View())) {
            nearest = entry;
        }
    }

    return Found::Success(nearest != nullptr ? nearest->id : AssetId{});
}

Result<bool> TerrainLayerInfoAssets::IsNamed(const AssetId& asset,
                                             StringView layerName) const noexcept {
    auto entry = session_.Service().Index().FindById(asset);
    if (!entry) {
        return Result<bool>::Failure(entry.Error());
    }

    return LayerInfoIs(*entry.Value())
               ? Result<bool>::Success(LayerInfoHasName(*entry.Value(), layerName))
               : Result<bool>::Failure(ErrorCode::InvalidArgument);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
