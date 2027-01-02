// 메모리에 놓은 프로젝트에서 식물을 내보내는 시험의 도우미다(Docs/Design/Foliage 19.10절).
#pragma once

#include "../../PlantGraphTools/Tests/PlantNodeTestSupport.h"

#include <AssetDatabase/Tests/AssetDatabaseTestSupport.h>
#include <AssetDatabase/Tests/MemoryFileSystem.h>

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/ProjectLayout.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <Object/ObjectRegistry.h>
#include <PlantGraph/Nodes/PlantExportSettings.h>
#include <PlantGraph/Nodes/PlantExportSettings.generated.h>
#include <PlantGraph/PlantGraph.h>
#include <PlantGraphExport/PlantExporter.h>

namespace rocks::test::plant_export {

inline constexpr StringView BarkPath = "/Game/Materials/Bark";
inline constexpr StringView OtherPath = "/Game/Materials/Other";
inline constexpr StringView LeafPath = "/Game/Leaves/Leaf";
inline constexpr StringView OakPath = "/Game/Trees/Oak";

// 나무껍질과 잎 하나를 쓰는 나무의 그래프다. 몇 해 자란 것에 메시와 잎과 Export 노드를 잇는다.
struct PlantTree {
    PlantTree(plant_graph_tools::PlantToolsEnv& env, AssetId bark, AssetId leaf) noexcept;

    // Export 노드를 더 잇는다.
    template <class Fill>
    Guid AddExport(Fill&& fill) noexcept {
        const Guid added = document.AddAfter(distributor, "Plant.Export", "Mesh");
        plant_graph_tools::SetPlantSettings<plant::PlantExportSettings>(document, added, fill);
        return added;
    }

    void SetBark(AssetId bark) noexcept;
    void SetLeaf(AssetId leaf) noexcept;
    void RemoveNode(Guid node) noexcept;

    plant_graph_tools::PlantTestDocument document;
    Guid builder;
    Guid palette;
    Guid distributor;
};

// 머티리얼 둘과 잎 메시 하나가 있는 프로젝트다. 실패는 ready가 거짓이 된다.
//
//   PlantExportProject project("name");
//   REQUIRE(project.ready);
//   PlantTree tree = project.Tree();
//   tree.AddExport([](plant::PlantExportSettings& settings) noexcept { ... });
//   project.Put(OakPath, tree);
//   project.Export(OakPath);
//   CHECK(project.Item().state == plant::PlantExportState::Written);
//   project.Read<SkeletalMesh>("/Game/Trees/Oak_Mesh", [](const SkeletalMesh& mesh) { ... });
class PlantExportProject {
public:
    // version은 에셋을 저장한 엔진이다.
    explicit PlantExportProject(const char* tag,
                                EngineVersion version = asset_test::TestEngineVersion) noexcept;

    PlantTree Tree() noexcept {
        return PlantTree(env, Id(BarkPath), Id(LeafPath));
    }

    // 서비스를 버리고 파일에서 다시 연다.
    void Reopen() noexcept;

    // tree를 path의 그래프에 쓰고 저장한 뒤 Reopen한다. 없으면 만든다. 기록은 남는다.
    void Put(StringView path, const PlantTree& tree) noexcept;
    // path의 그래프를 내보내고 그 뒤에 Reopen한다. 호출이 실패하면 시험이 실패한다.
    void Export(StringView path, const plant::PlantExportOptions& options = {}) noexcept;

    // 마지막 Export의 결과다. 없으면 시험이 실패한다.
    const plant::PlantExportItem& Item(usize index = 0) noexcept;

    bool Has(StringView path) noexcept;
    AssetId Id(StringView path) noexcept;
    // path의 파일의 내용이다.
    Span<const uint8> Bytes(StringView path) noexcept;
    usize AssetCount() const noexcept;

    // 단면 에셋을 만들고 저장한다.
    void AddProfile(StringView path, Span<const float> radii) noexcept;
    // 8비트 높이 그림을 만들고 저장한다. 그림은 heights.Size() × 1이다.
    void AddHeights(StringView path, Span<const uint8> heights, bool isSrgb = false) noexcept;

    // 빈 에셋을 만든다. 저장은 Edit가 한다.
    void Make(StringView path, TypeId type) noexcept {
        (void)Create(path, type);
    }

    ObjectHandle Open(StringView path) noexcept;
    void Save(StringView path) noexcept;
    void Delete(StringView path) noexcept;

    template <class T, class Body>
    void Read(StringView path, Body&& body) noexcept {
        EditorPackageSet& packages = service->Packages();
        auto borrowed = packages.Registry().Resolve<T>(packages.Access(), Open(path));
        REQUIRE(borrowed);
        auto value = borrowed.Value().Get();
        REQUIRE(value);
        body(*value.Value());
    }

    // 고치고 저장한다.
    template <class T, class Body>
    void Edit(StringView path, Body&& body) noexcept {
        EditorPackageSet& packages = service->Packages();
        const ObjectHandle asset = Open(path);
        {
            auto borrowed = packages.Registry().ResolveForWrite<T>(packages.Access(), asset);
            REQUIRE(borrowed);
            auto value = borrowed.Value().Get();
            REQUIRE(value);
            body(*value.Value());
        }

        Save(path);
    }

    plant_graph_tools::PlantToolsEnv env;
    asset_database_test::TempProject root;
    String engineRoot;
    ProjectLayout layout;
    bool isPlaced;
    asset_database_test::MemoryFileSystem files;
    AssetTypeHookTable hooks;
    asset_database_test::ManualAssetClock clock;
    AssetDatabaseLock lock;
    UniquePtr<AssetService> service;
    Array<plant::PlantExportItem> items;
    bool ready = false;

protected:
    // 만들기만 하고 저장하지 않는다.
    ObjectHandle Create(StringView path, TypeId type) noexcept;

private:
    EngineVersion version_;
    void AddLeaf() noexcept;

    uint32 openCount_ = 0;
    uint64 madeCount_ = 0;
    plant::PlantExportItem missing_;
};

} // namespace rocks::test::plant_export
