#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <TerrainTools/Files/TerrainFileFormatRegistry.h>
#include <TerrainTools/Files/TerrainSampleFile.h>
#include <TerrainTools/Files/TerrainSampleImage.h>
#include <TerrainTools/World/TerrainWeightExport.h>
#include <TestSupport/Test.h>

#include "TerrainGatedWeightFormat.h"
#include "TerrainPaintLayersTestSupport.h"
#include "TerrainTransferTestSupport.h"

// 칠 layer가 있는 지형에서 Import/Export 도구를 켠 장면이다(Docs/Design/Terrain 8.10.6절 TN8e2).
// 칠 layer는 풀과 바위, layer info가 없는 "Bare"이고, 구멍의 엔진 패키지도 있다.
namespace rocks::test::terrain_editor::layer_transfer_support {

using namespace paint_layers_support;
using namespace transfer_support;
using import_support::GatedWeightFormat;
using import_support::OpenWeightGateOnExit;

inline constexpr uint8 LayerTestWeight = 77;

struct LayerTransferScene : TransferSceneOf<PanelSceneOf<LayersScene>> {
    explicit LayerTransferScene(AssetEnv& env) noexcept : TransferSceneOf(env) {
        tools.withHoleLayer = true;
    }

    bool StartLayerTransfer(AssetEnv& env) noexcept {
        assets.assets = &Session();
        return folder.created && StartLayers(env) &&
               Mode()->SetTool(TerrainToolKind::ImportExport) && Settle();
    }

    Name PaintName(StringView name) noexcept {
        return LayersScene::Layer(name);
    }

    // 정점마다 다르고 0과 255도 든 값이다.
    static TerrainWeightImage Weights(const TerrainFileSize& size, uint32 first) noexcept {
        TerrainWeightImage image;
        image.size = size;
        CHECK(image.values.TryResize(size.Count()));
        for (usize index = 0; index < image.values.Size(); ++index) {
            image.values[index] = static_cast<uint8>(first + index);
        }

        return image;
    }

    bool WriteWeights(StringView name, const TerrainWeightImage& image) noexcept {
        const StringView path = folder.Path(name);
        return TerrainWeightFile::Write(ImportTestFolder::Files(), path,
                                        tools.setup.service.FileFormats().FindWeight(path), image)
                   .outcome == TerrainFileOutcome::Success;
    }

    bool ReadWeights(StringView name, TerrainWeightImage& image) noexcept {
        const StringView path = folder.Path(name);
        TerrainWeightFile file;
        if (file.Open(ImportTestFolder::Files(), path,
                      tools.setup.service.FileFormats().FindWeight(path), false)
                .IsError()) {
            return false;
        }

        image.size = file.Sizes()[0];
        return !file.Read(ImportTestFolder::Files(), 0, image.values).IsError();
    }

    // layer를 체크하고 가져올 파일을 정해 연다.
    void ChooseLayer(StringView layer, StringView name) noexcept {
        Mode()->SetLayerFileSelected(layer, true);
        Mode()->ChooseLayerFile(layer, folder.Path(name));
        FinishImport();
    }

    // 지금 고른 edit layer의 weight다.
    TerrainWeightImage LayerWeights(const AssetId& layerInfo) noexcept {
        TerrainWeightImage image;
        CHECK(ReadTerrainLayerWeights(tools.setup.GetWorld(), Mode()->TerrainGuid(),
                                      tools.target->EditLayer(), layerInfo, image));
        CHECK(image.size == TransferTestExtent);
        return image;
    }

    TerrainWeightImage MergedWeights(const AssetId& layerInfo) noexcept {
        TerrainWeightImage image;
        CHECK(ReadTerrainMergedWeights(tools.setup.GetWorld(), Mode()->TerrainGuid(), layerInfo,
                                       image));
        return image;
    }

    static bool IsSameWeights(const TerrainWeightImage& left,
                              const TerrainWeightImage& right) noexcept {
        if (!(left.size == right.size) || left.values.Size() != right.values.Size()) {
            return false;
        }

        for (usize index = 0; index < left.values.Size(); ++index) {
            if (left.values[index] != right.values[index]) {
                return false;
            }
        }

        return true;
    }
};

} // namespace rocks::test::terrain_editor::layer_transfer_support

#endif // ROCKS_WITH_EDITOR_DATA
