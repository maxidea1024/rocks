#pragma once

#include "PlantExportContext.h"
#include "PlantExportTargets.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/AssetService.h>
#include <NodeGraph/GraphDocument.h>
#include <PlantGraphExport/PlantExporter.h>
#include <PlantGraphExport/PlantPackageMeshes.h>
#include <PlantGraphExport/PlantPackageSurfaces.h>
#include <PlantGraphTools/Export/PlantExportDraft.h>
#include <PlantGraphTools/Export/PlantExportNodes.h>
#include <PlantGraphTools/Export/PlantLeafMesh.h>
#include <PlantGraphTools/Graph/PlantGraphNodeRegistry.h>
#include <PlantGraphTools/Graph/PlantGraphRunner.h>

namespace rocks::plant {

// Export 노드 하나를 에셋으로 쓴다(Docs/Design/Foliage 19.4절). 한 번만 쓴다.
class PlantNodeExport {
public:
    struct Settings {
        AssetService& service;
        // 쓰지 않으면 null이다.
        const AssetDatabaseLock* lock;
        const PlantExportOptions& options;
        const PlantGraphNodeRegistry& nodes;
        // 같은 그래프의 노드들이 계산을 나눠 쓴다.
        PlantGraphRunner& runner;
        const nodegraph::GraphDocument& document;
        const PlantExportNode& node;
        // 그래프에 있는 이 노드의 기록이다. 없으면 null이다.
        const PlantExportRecord* record;
    };

    PlantNodeExport(const Settings& settings, PlantExportItem& item, Allocator& allocator) noexcept;

    // 결과는 item에 적는다. 노드의 잘못이나 에셋의 문제면 성공하고 item이 Failed다.
    //
    // 오류: 취소, 할당 실패.
    Result<void> Run() noexcept;

    // 그래프에 적을 새 기록이다. HasRecord일 때만 쓴다.
    const PlantExportRecord& Record() const noexcept {
        return next_;
    }

    bool HasRecord() const noexcept {
        return hasRecord_;
    }

private:
    // 쓸 에셋 하나다.
    struct Output {
        AssetId id{};
        ObjectHandle asset{};
        bool isNew = false;
        bool isSaved = false;
    };

    Result<void> Export() noexcept;
    Result<void> Compute() noexcept;
    Result<void> FindTargets() noexcept;
    Result<void> ReadLeaves() noexcept;
    Result<void> MakeDraft() noexcept;
    Result<void> CheckMaterials() noexcept;
    Result<void> WarnMaskedLeaves() noexcept;
    Result<void> WarnMovedMesh() noexcept;
    bool IsUnchanged() const noexcept;
    Result<void> Write() noexcept;
    Result<void> OpenOutput(const PlantExportTarget& target, TypeId type, Output& out) noexcept;
    Result<void> FillOutputs() noexcept;
    Result<void> Save(Output& output, const PlantExportTarget& target) noexcept;
    Result<void> MakeRecord() noexcept;
    Result<void> MakeBrokenRecord() noexcept;
    Result<void> ReadCollision() noexcept;

    // 영어 문장을 item의 까닭으로 적고 실패한다.
    template <class... Args>
    Result<void> Stop(StringView format, const Args&... args) noexcept;
    // 할당 실패와 취소는 그대로 돌려주고 나머지는 까닭을 적는다.
    Result<void> StopAt(StringView what, StringView path, ErrorCode error,
                        const AssetDiagnostic* diagnostic = nullptr) noexcept;
    template <class... Args>
    Result<void> Warn(StringView format, const Args&... args) noexcept;

    bool IsSkeletal() const noexcept;
    // 이번에 쓸 메시의 기록이다. 다른 메시의 것이거나 없으면 null이다.
    const PlantExportRecord* OwnRecord() const noexcept;

    const Settings& settings_;
    PlantExportItem& item_;
    Allocator& allocator_;
    EditorPackageSet& packages_;
    PlantPackageMeshes meshes_;
    PlantPackageSurfaces surfaces_;
    PlantValue value_;
    PlantExportTargets targets_;
    Array<PlantLeafMesh> leaves_;
    Array<ObjectHandle> leafObjects_;
    Array<AssetId> leafAssets_;
    PlantExportDraft draft_;
    ContentHash fingerprint_{};
    Output mesh_;
    Output skeleton_;
    Output physics_;
    bool replacesCollision_ = true;
    ContentHash collision_{};
    PlantExportRecord next_;
    bool hasRecord_ = false;
};

} // namespace rocks::plant
