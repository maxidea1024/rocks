#pragma once

#include "IgnisAssemblyMeshFixture.h"
#include "SavedAssetFixture.h"

// 높이 그림으로 미는 보통 메시의 굽기 시험 지원이다(Docs/Design/Ignis 14.8.10절).
namespace rocks::ignis_extract_test {

inline constexpr uint64 DisplacedVariant = 0x110;
inline constexpr StringView DisplacedMeshPath = "/Game/Ignis/Displaced";

struct DisplacedMeshAssets {
    AssetId mesh;
    AssetId height;
};

// spec의 메시를 만들고 높이 그림으로 민다. 경로와 variant는 여기서 정한다.
inline bool MakeDisplacedMesh(Fixture& fixture, DisplacedMeshAssets& out,
                              BakeTestMeshSpec spec = {}) noexcept {
    spec.path = DisplacedMeshPath;
    spec.variant = DisplacedVariant;
    auto mesh = MakeBakeTestMesh(fixture.set, Seed, spec);
    auto height = MakeHeightTexture(fixture);
    if (!mesh || !height || !DisplaceMesh(fixture.set, mesh.Value(), height.Value())) {
        return false;
    }

    out = {mesh.Value(), height.Value()};
    return true;
}

inline bool ScaleDisplacement(Fixture& fixture, AssetId mesh, float magnitude) noexcept {
    return EditAsset<StaticMesh>(fixture, mesh, [magnitude](StaticMesh& value) noexcept {
        value.displacementMaps[0].magnitude = magnitude;
    });
}

// ShortBlock이 미는 메시를 쓰는 Cornell box다.
struct DisplacedScene : Fixture {
    explicit DisplacedScene(const BakeTestMeshSpec& spec = {}) noexcept {
        ready = ready && Build() && MakeDisplacedMesh(*this, assets, spec) &&
                UseMesh(*this, CornellPart::ShortBlock, assets.mesh);
    }

    DisplacedMeshAssets assets;
};

// 미는 메시와 높이 그림을 파일로 저장해 닫아 둔 Cornell box다.
struct SavedDisplacedScene : SavedAssetFixture {
    explicit SavedDisplacedScene(const char* tag) noexcept : SavedAssetFixture(tag) {
        ready = ready && fixture.Build() && MakeDisplacedMesh(fixture, assets) &&
                UseMesh(fixture, CornellPart::ShortBlock, assets.mesh);
        const AssetId files[] = {assets.mesh, assets.height};
        ready = ready && Store(files);
    }

    DisplacedMeshAssets assets;
};

} // namespace rocks::ignis_extract_test
