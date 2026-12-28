#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Collision/BodyMaterial.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <TerrainTools/Collision/TerrainCollisionLayer.h>
#include <TerrainTools/Collision/TerrainCollisionSource.h>

namespace rocks {

namespace editor {
class EditorWorldServices;
} // namespace editor

// 에디터의 충돌 값 소스다(Docs/Design/Terrain 4.6절 5 TN3c1 세부 — UE의 layer info·물리 재질
// 직접 참조 자리). 병합 처리(TerrainWorldMerge::Process)가 충돌 데이터를 만들며 물으면 편집 World
// 서비스 목록으로 에셋을 열어 답한다(칠 layer 소스 TerrainEditorPaintLayers와 같은 길).
//
// - FindLayer: layer info 패키지의 대표 TerrainLayerInfo에서 minimumCollisionRelevanceWeight와
//   physicalMaterial(hard 참조 — layer info와 함께 상주한다)을 읽는다. 물리 재질은
//   PhysicalMaterial로 풀어 그 Id()를 돌려준다(참조가 비면 빈 id).
// - FindBodyMaterial: 물리 재질 패키지의 대표 에셋을 ReadPhysicalBodyMaterial로 읽는다.
//
// 값을 기억해 두지 않는다(패키지 handle 세대 검사 — 부를 때마다 OpenAsset, 열린 패키지면 찾기만
// 한다). 로그를 남기지 않는다(병합·만들기가 component와 함께 남긴다).
//
// 사용 예(편집 World 서비스가 처리기에 빌려준다):
//   TerrainEditorCollisionSource collision(services);
//   TerrainEditorMerge merge(world, history, paintLayers, collision, modulation, meshes);
//
// 수명: services를 빌리고 그보다 먼저 부순다. 게임 스레드 전용이고 TerrainEditorPaintLayers와 같은
// 자리에서 부른다.
class ROCKS_TERRAINEDITOR_API TerrainEditorCollisionSource final : public TerrainCollisionSource {
public:
    explicit TerrainEditorCollisionSource(editor::EditorWorldServices& services) noexcept
        : services_(services) {
    }

    TerrainEditorCollisionSource(const TerrainEditorCollisionSource&) = delete;
    TerrainEditorCollisionSource& operator=(const TerrainEditorCollisionSource&) = delete;

    // layer info의 충돌 값을 out에 쓴다. 오류: OpenAsset의 오류(열린 World 없음 NotReady 등), 대표
    // 에셋 찾기의 오류, 대표가 TerrainLayerInfo가 아님·물리 재질 참조가 PhysicalMaterial의 대표
    // 에셋이 아님 InvalidArgument, 참조를 풀지 못함(그 오류). 실패하면 out을 바꾸지 않는다.
    Result<void> FindLayer(const AssetId& layerInfo, TerrainCollisionLayer& out) noexcept override;

    // 물리 재질 값을 out에 쓴다(source는 그 에셋 id). 오류: OpenAsset·대표 에셋 찾기의 오류,
    // 대표가 PhysicalMaterial이 아님·범위 밖 값 InvalidArgument(FindLayer와 같은 코드), 그 밖의
    // ReadPhysicalBodyMaterial 오류. 실패하면 out을 바꾸지 않는다.
    Result<void> FindBodyMaterial(const AssetId& physicalMaterial,
                                  BodyMaterial& out) noexcept override;

private:
    editor::EditorWorldServices& services_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
