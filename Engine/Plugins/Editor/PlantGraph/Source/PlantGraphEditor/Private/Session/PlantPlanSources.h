#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Object/AssetId.h>
#include <PlantGraphExport/PlantPackageGraphs.h>
#include <PlantGraphExport/PlantPackageMeshes.h>
#include <PlantGraphExport/PlantPackageSurfaces.h>
#include <PlantGraphTools/Graph/PlantGraphProblem.h>
#include <PlantGraphTools/Parameters/PlantResolvedDocument.h>

namespace rocks {

class WorkerScheduler;

} // namespace rocks

namespace rocks::editor {

class EditorAssetSession;

} // namespace rocks::editor

namespace rocks::plant {

class PlantGraphNodeRegistry;
class PlantGraphPlan;

// 그래프 편집기와 인스턴스 편집기가 계획을 만들 때 쓰는 것이다(Docs/Design/Foliage 21.4, 21.10절):
// 노드가 쓰는 메시, 그림, 안쪽 그래프와 마지막으로 푼 문서다.
//
// 사용 예(창의 MakePlan):
//   if (auto built = sources.Resolved().Build(...); !built) { return built; }   // 그래프를 빌린
//   동안 if (auto opened = sources.OpenSubgraphs(nodes, graph, problems); !opened) { return opened;
//   } return sources.Plan(nodes, target, plan, problems);
//   ...
//   if (sources.DropChanged(session.Problems())) { session.Invalidate(...); }   // 프레임마다
//
// 수명: session과 scheduler가 이 값보다 오래 산다. UI 스레드 전용이다.
class PlantPlanSources final {
public:
    PlantPlanSources(Allocator& allocator, editor::EditorAssetSession& session,
                     WorkerScheduler* scheduler) noexcept;

    PlantPlanSources(const PlantPlanSources&) = delete;
    PlantPlanSources& operator=(const PlantPlanSources&) = delete;

    // 마지막으로 푼 문서다. 계산의 문제는 이 문서의 노드를 가리킨다.
    PlantResolvedDocument& Resolved() noexcept {
        return resolved_;
    }

    // 푼 문서의 Subgraph를 펼친다. self는 보는 그래프다. 객체를 빌린 동안에는 부르지 않는다. 오류는
    // PlantResolvedDocument::OpenSubgraphs와 같다.
    Result<void> OpenSubgraphs(const PlantGraphNodeRegistry& nodes, AssetId self,
                               Array<PlantGraphProblem>& problems) noexcept;

    // 푼 문서의 target까지의 계획을 만든다. 출력이 여럿인 노드면 output의 것이고, 그런 핀이 없으면
    // 화면에 보일 수 있는 첫 출력이다. 오류는 PlantGraphPlan::Build와 같다.
    Result<void> Plan(const PlantGraphNodeRegistry& nodes, const Guid& target, Name output,
                      PlantGraphPlan& plan, Array<PlantGraphProblem>& problems) noexcept;

    // 읽어 둔 것이 낡았으면 잊는다. 잊은 것이 있거나, problems에 있는 읽지 못한 에셋이 새로 생겼을
    // 수 있으면 참이다.
    bool DropChanged(Span<const PlantGraphProblem> problems) noexcept;

    // 메시와 그림을 모두 잊는다.
    void Clear() noexcept;

    PlantPackageGraphs& Graphs() noexcept {
        return graphs_;
    }

private:
    // target의 어느 출력을 볼지 정해, 볼 노드를 준다.
    Result<Guid> FindShown(const PlantGraphNodeRegistry& nodes, const Guid& target,
                           Name output) noexcept;

    Allocator& allocator_;
    editor::EditorAssetSession& session_;
    PlantPackageMeshes meshes_;
    PlantPackageSurfaces surfaces_;
    PlantPackageGraphs graphs_;
    PlantResolvedDocument resolved_;
    uint64 revision_ = 0;
};

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
