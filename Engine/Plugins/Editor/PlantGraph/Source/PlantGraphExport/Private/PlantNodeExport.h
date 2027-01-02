#pragma once

#include "PlantExportContext.h"
#include "PlantExportReport.h"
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
#include <PlantGraphTools/Graph/PlantGraphPlan.h>
#include <PlantGraphTools/Graph/PlantGraphProblem.h>
#include <PlantGraphTools/Graph/PlantGraphRunner.h>
#include <PlantGraphTools/Subgraph/PlantNodeOrigins.h>

namespace rocks::plant {

// Export 노드 하나를 에셋으로 쓴다(Docs/Design/Foliage 19.4절). 한 번만 쓴다.
class PlantNodeExport : PlantExportReport {
public:
    struct Settings {
        AssetService& service;
        // 쓰지 않으면 null이다.
        const AssetDatabaseLock* lock;
        const PlantExportOptions& options;
        const PlantGraphNodeRegistry& nodes;
        const nodegraph::GraphDocument& document;
        // document를 펼친 기록이다.
        const PlantNodeOrigins& origins;
        const PlantExportNode& node;
        // 그래프에 있는 이 노드의 기록이다. 없으면 null이다.
        const PlantExportRecord* record;
        // PlantTargetRequest::coming이다.
        Span<const AssetId> coming;
        // 값을 바꾼 에셋을 더한다.
        Array<AssetId>& changed;
    };

    PlantNodeExport(const Settings& settings, PlantExportItem& item, Allocator& allocator) noexcept;

    // IsDone까지 NeedsWork면 Work를, 아니면 Advance를 부른다. 결과는 item에 적는다. 노드의 잘못이나
    // 에셋의 문제면 성공하고 item이 Failed다. 두 함수의 오류: 취소, 할당 실패. 그때도 끝난 것이다.
    bool IsDone() const noexcept {
        return phase_ == Phase::Done;
    }

    bool NeedsWork() const noexcept {
        return phase_ == Phase::Compute || phase_ == Phase::Draft;
    }

    // 패키지의 소유 스레드다.
    Result<void> Advance() noexcept;
    // 에셋을 만지지 않는다. 아무 스레드에서나 부른다.
    Result<void> Work(PlantGraphRunner& runner) noexcept;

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

    enum class Phase : uint8 {
        Begin,
        Compute,
        Gather,
        Draft,
        Finish,
        Done
    };

    // step을 마치고 next로 간다. 실패했거나 결과가 정해졌으면 끝이다.
    Result<void> EndPhase(Result<void>&& step, Phase next) noexcept;
    Result<void> Begin() noexcept;
    Result<void> MakePlan() noexcept;
    // 계산의 문제와 경고를 item에 적고 잎을 읽는다.
    Result<void> Gather() noexcept;
    Result<void> Finish() noexcept;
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

    bool IsSkeletal() const noexcept;
    // 이번에 쓸 메시의 기록이다. 다른 메시의 것이거나 없으면 null이다.
    const PlantExportRecord* OwnRecord() const noexcept;
    bool IsMeshEdited() const noexcept;

    Settings settings_;
    EditorPackageSet& packages_;
    PlantPackageMeshes meshes_;
    PlantPackageSurfaces surfaces_;
    PlantGraphPlan plan_;
    Array<PlantGraphProblem> problems_;
    // 계획하거나 계산하다가 난 오류다. 까닭은 problems_에 있다.
    Result<void> computed_ = Result<void>::Success();
    Phase phase_ = Phase::Begin;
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
