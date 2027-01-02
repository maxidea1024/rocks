#pragma once

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <PlantGraphExport/PlantLeafIssue.h>
#include <PlantGraphExport/PlantPackageState.h>
#include <PlantGraphTools/Export/PlantLeafMesh.h>
#include <PlantGraphTools/Meshes/PlantMeshSource.h>
#include <Task/WorkerScheduler.h>

namespace rocks::plant {

// 편집 패키지의 원본에서 메시를 빌드해 식물 그래프에 준다(Docs/Design/Foliage 19.7절). 줄인 대체
// 메시나 스트리밍을 거치지 않으므로 명령과 편집기가 같은 나무를 만든다. NotReady를 돌려주지 않는다.
//
// 사용 예:
//   PlantPackageMeshes meshes(allocator, packages, scheduler);
//   auto built = plan.Build(nodes, objects, access, document, targets, problems, &meshes);
//   ... 계산한 뒤 잎마다 ...
//   auto read = meshes.ReadLeaf(reference, {.expands = true}, leaf);
//
// 메시의 패키지를 열고 닫지 않는다. 부른 쪽이 EditorPackageSet::DiscardOpened로 닫는다.
//
// 스레드: packages의 소유 스레드 전용이다. 수명: packages와 scheduler가 이 값보다 오래 산다.
// allocator는 준 메시보다 오래 살고 아무 스레드에서나 부를 수 있어야 한다.
class PlantPackageMeshes final : public PlantMeshSource {
public:
    struct LeafOptions {
        // 삼각형도 읽는다.
        bool expands = false;
        // 지금 만들 메시다. 새로 만들면 null이다.
        AssetId target{};
    };

    PlantPackageMeshes(Allocator& allocator, EditorPackageSet& packages,
                       WorkerScheduler* scheduler = nullptr) noexcept
        : allocator_(allocator), packages_(packages), scheduler_(scheduler), entries_(allocator) {
    }

    PlantPackageMeshes(const PlantPackageMeshes&) = delete;
    PlantPackageMeshes& operator=(const PlantPackageMeshes&) = delete;

    // 조립 메시와 높이 그림으로 미는 메시는 Unsupported다.
    ROCKS_PLANTGRAPHEXPORT_API Result<SharedPtr<const PlantSourceMesh>>
    Find(const SoftObjectRef<StaticMesh>& mesh) noexcept override;

    // 잎으로 쓸 메시의 이름과 슬롯, 붙임의 수를 out에 채우고 그 객체를 돌려준다. 쓸 수 없는 메시면
    // 성공하고 issue에 적는다. 그러면 out과 돌려준 값은 쓰지 않는다.
    //
    // 오류: 할당 실패.
    ROCKS_PLANTGRAPHEXPORT_API Result<ObjectHandle> ReadLeaf(const SoftObjectRef<StaticMesh>& mesh,
                                                             const LeafOptions& options,
                                                             PlantLeafMesh& out,
                                                             PlantLeafIssue& issue) noexcept;

    // 읽은 뒤에 바뀌거나 닫힌 것을 버린다. 버린 것이 있으면 참이고, 이것을 쓴 계획은 낡았다.
    //
    // 사용 예(편집기, 프레임마다):
    //   if (meshes.DropChanged()) { session.Invalidate(PlantGraphSession::Change::Settled); }
    ROCKS_PLANTGRAPHEXPORT_API bool DropChanged() noexcept;

    // 읽은 것을 모두 버린다.
    ROCKS_PLANTGRAPHEXPORT_API void Clear() noexcept;

private:
    // 읽은 메시다. state가 지금과 다르면 다시 읽는다.
    struct Entry {
        PlantPackageState state;
        SharedPtr<const PlantSourceMesh> mesh;
    };

    AssetId IdOf(ObjectHandle object) const noexcept;
    // 가장 자세한 LOD를 빌드한다.
    Result<void> BuildGeometry(ObjectHandle mesh, PlantLeafGeometry& out) noexcept;
    Result<void> ReadSlots(ObjectHandle mesh, PlantLeafMesh& out) noexcept;
    // stack은 mesh를 품은 메시들이다.
    Result<uint32> CountAttachments(ObjectHandle mesh, AssetId target, Array<ObjectHandle>& stack,
                                    PlantLeafIssue& issue) noexcept;

    Allocator& allocator_;
    EditorPackageSet& packages_;
    WorkerScheduler* scheduler_;
    Array<Entry> entries_;
};

} // namespace rocks::plant
