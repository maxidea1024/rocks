#include <HlodBuild/ReadHlodLayers.h>

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/OpenedPackages.h>
#include <Hlod/HlodLayerAsset.generated.h>
#include <Hlod/HlodLayerAsset.h>
#include <Hlod/HlodLayerLink.h>
#include <Hlod/HlodLayerRules.h>
#include <HlodBuild/HlodCollectedSources.h>
#include <Object/ObjectRegistry.h>
#include <World/Streaming/HlodStages.h>

namespace rocks {

namespace {

class LayerReader {
public:
    LayerReader(Allocator& allocator, EditorPackageSet& packages, HlodLayerSet& out) noexcept
        : allocator_(allocator), packages_(packages), out_(out), materials_(allocator) {
    }

    // layer와 그 위의 부모를 읽는다.
    Result<bool> Add(const AssetId& layer) noexcept {
        Array<HlodLayerLink> chain(allocator_);
        for (AssetId current = layer; !current.IsNull() && chain.Size() <= MaxHlodStages;) {
            auto at = Find(current);
            if (!at) {
                return Result<bool>::Failure(at.Error());
            }

            if (out_.error != ErrorCode::None || out_.problem != HlodLayerProblem::None) {
                return Result<bool>::Success(false);
            }

            if (auto added = chain.TryPushBack({current, materials_[at.Value()]}); !added) {
                return Result<bool>::Failure(added.Error());
            }

            current = out_.layers[at.Value()].parent;
        }

        out_.problem = CheckHlodLayerChain(chain.View());
        out_.problemLayer = out_.problem == HlodLayerProblem::None ? AssetId{} : layer;
        return Result<bool>::Success(out_.problem == HlodLayerProblem::None);
    }

private:
    // out.layers의 번호다. 처음 보는 층이면 읽어 더한다.
    Result<usize> Find(const AssetId& layer) noexcept {
        for (usize index = 0; index < out_.layers.Size(); ++index) {
            if (out_.layers[index].layer == layer) {
                return Result<usize>::Success(index);
            }
        }

        HlodLayerParent row;
        row.layer = layer;
        HlodLayerMaterials materials = HlodLayerMaterials::Source;
        if (auto read = Read(row, materials); !read) {
            if (read.Error() == ErrorCode::OutOfMemory) {
                return Result<usize>::Failure(read.Error());
            }

            out_.error = read.Error();
        }

        if (out_.error != ErrorCode::None || out_.problem != HlodLayerProblem::None) {
            out_.problemLayer = layer;
            return Result<usize>::Success(0);
        }

        auto added = materials_.TryPushBack(materials);
        added = added ? out_.layers.TryPushBack(row) : Move(added);
        return added ? Result<usize>::Success(out_.layers.Size() - 1)
                     : Result<usize>::Failure(added.Error());
    }

    Result<void> Read(HlodLayerParent& row, HlodLayerMaterials& materials) noexcept {
        OpenedPackages opened(allocator_, packages_);
        if (auto begun = opened.Begin(); !begun) {
            return begun;
        }

        auto package = packages_.Open(row.layer);
        if (!package) {
            return Result<void>::Failure(package.Error());
        }

        ObjectRegistry& registry = packages_.Registry();
        auto object = registry.FindChild(packages_.Access(), package.Value(), "");
        if (!object) {
            return Result<void>::Failure(object.Error());
        }

        auto borrowed = registry.Resolve<HlodLayerAsset>(packages_.Access(), object.Value());
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        row.parent = value.Value()->parentLayer.asset;
        materials = HlodLayerMaterialsOf(*value.Value());
        out_.problem = CheckHlodLayer(*value.Value());
        return Result<void>::Success();
    }

    Allocator& allocator_;
    EditorPackageSet& packages_;
    HlodLayerSet& out_;
    // out.layers와 같은 차례다.
    Array<HlodLayerMaterials> materials_;
};

} // namespace

Result<bool> ReadHlodLayers(Allocator& allocator, EditorPackageSet& packages,
                            const HlodCollectedSources& collected, HlodLayerSet& out) noexcept {
    LayerReader reader(allocator, packages, out);
    Array<AssetId> seen(allocator);
    for (const HlodCellSources& cell : collected.cells) {
        if (seen.Contains(cell.layer)) {
            continue;
        }

        if (auto added = seen.TryPushBack(cell.layer); !added) {
            return Result<bool>::Failure(added.Error());
        }

        auto read = reader.Add(cell.layer);
        if (!read || !read.Value()) {
            return read;
        }
    }

    return Result<bool>::Success(true);
}

Result<bool> ReadHlodLayer(Allocator& allocator, EditorPackageSet& packages, const AssetId& layer,
                           HlodLayerSet& out) noexcept {
    LayerReader reader(allocator, packages, out);
    return reader.Add(layer);
}

} // namespace rocks
