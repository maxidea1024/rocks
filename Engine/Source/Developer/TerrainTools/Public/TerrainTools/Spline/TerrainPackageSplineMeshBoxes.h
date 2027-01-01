#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Spline/TerrainSplineMeshBoxes.h>
#include <World/SceneComponent.h>

namespace rocks {

class EditorPackageSet;
struct TargetProfile;

// 메시의 상자를 에디터 패키지로 답한다(Docs/Design/Terrain 8.13.6절). 편집 World 없이 지형을 만들고
// 저장하는 commandlet, 자동화, 절차 생성이 쓴다. 에셋을 읽는 World(편집 World, 게임 World)는
// TerrainSplineWorldMeshBoxes를 쓴다. 두 답은 같은 프로파일로 쿠킹한 메시면 같다.
//
// 에디터 메시 패키지에는 렌더 데이터가 없으므로 처음 물을 때 LOD 0을 쿠킹과 같은 방법으로 빌드해
// 잰다(BuildStaticMeshBounds). 답과 실패를 적어 두고 다음부터는 그것을 준다. 늘 바로 답하므로
// NotReady가 없고 ReadySerial은 0이다. 연 패키지는 packages가 쥔다.
//
// 사용 예(profile은 에디터와 같은 호스트 프로파일 — ReadHostTargetProfile):
//   TerrainPackageSplineMeshBoxes boxes(project.Packages(), profile);
//   auto done = TerrainSplineMeshUpdate::Process(world, terrainGuid, boxes, sink, outcome);
//
// 수명: packages와 profile을 빌리고 둘보다 먼저 부순다. 스레드: packages의 소유 스레드이자 World의
// 게임 스레드에서만 부른다.
class ROCKS_TERRAINTOOLS_API TerrainPackageSplineMeshBoxes final : public TerrainSplineMeshBoxes {
public:
    TerrainPackageSplineMeshBoxes(EditorPackageSet& packages, const TargetProfile& profile) noexcept
        : packages_(packages), profile_(profile) {
    }

    TerrainPackageSplineMeshBoxes(const TerrainPackageSplineMeshBoxes&) = delete;
    TerrainPackageSplineMeshBoxes& operator=(const TerrainPackageSplineMeshBoxes&) = delete;

    // 로그를 남기지 않는다. 오류: EditorPackageSet::Open의 오류(색인에 없음 NotFound 등), 정적
    // 메시가 아님 TypeMismatch, 메시를 빌드하지 못한 까닭, 할당 실패. 실패는 Retry나
    // PackagesChanged까지 되풀이해 빌드하지 않는다. 다른 문맥(ObjectAccessScope — 엔진 콜백 안의
    // World 등)에서 불러도 된다: 읽는 동안만 packages의 문맥으로 바꾼다.
    Result<ComponentBounds> Find(const SoftObjectRef<StaticMesh>& mesh) noexcept override;

    bool PackagesChanged(Span<const AssetId> packages) noexcept override;

    void Retry() noexcept override;

private:
    struct Entry {
        AssetId asset;
        // None이면 bounds가 답이다.
        ErrorCode error = ErrorCode::None;
        ComponentBounds bounds;
    };

    // 메시를 빌드해 entry를 채운다.
    void Measure(Entry& entry) noexcept;

    EditorPackageSet& packages_;
    const TargetProfile& profile_;
    Array<Entry> entries_{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
