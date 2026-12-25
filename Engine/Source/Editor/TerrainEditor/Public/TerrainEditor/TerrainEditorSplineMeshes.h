#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/SoftObjectRef.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Spline/TerrainSplineMeshInfo.h>
#include <TerrainTools/Spline/TerrainSplineMeshSource.h>

namespace rocks {

namespace editor {

class EditorWorldServices;

} // namespace editor

// spline 점의 메시가 가진 socket을 편집 중인 에셋에서 읽는다(Docs/Design/Terrain 8.13.3절). 쥐지
// 않고 물을 때마다 읽으므로 저장하지 않은 편집도 보인다.
//
// 사용 예(지형 편집 World 서비스):
//   TerrainEditorSplineMeshes meshes(services);
//   auto edit = TerrainSplineEdit::Open(world, terrain, &meshes);
//
// Find의 오류: 에셋을 열지 못함, 정적 메시가 아니면 InvalidArgument, 객체 경로가 있는 참조
// Unsupported(정적 메시는 패키지의 대표 에셋이다), 할당 실패. 읽지 못한 메시는 Warning 로그도
// 남긴다. 같은 메시는 다시 읽힐 때까지 한 번이다.
//
// 수명: services를 빌린다. 게임 스레드 전용이고, 서비스 목록이 에셋을 열 수 있는 자리에서 부른다.
class ROCKS_TERRAINEDITOR_API TerrainEditorSplineMeshes final : public TerrainSplineMeshSource {
public:
    explicit TerrainEditorSplineMeshes(editor::EditorWorldServices& services) noexcept
        : services_(services) {
    }

    TerrainEditorSplineMeshes(const TerrainEditorSplineMeshes&) = delete;
    TerrainEditorSplineMeshes& operator=(const TerrainEditorSplineMeshes&) = delete;

    Result<const TerrainSplineMeshInfo*>
    Find(const SoftObjectRef<StaticMesh>& mesh) noexcept override;

private:
    // 메시를 열어 info_에 socket을 담는다.
    Result<void> Read(const SoftObjectRef<StaticMesh>& mesh) noexcept;
    void ReportFailure(const AssetId& mesh, ErrorCode error) noexcept;

    editor::EditorWorldServices& services_;
    // 읽지 못했다고 로그를 남긴 메시들이다.
    Array<AssetId> failed_{TerrainAllocator()};
    // 마지막 Find의 답이다.
    TerrainSplineMeshInfo info_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
