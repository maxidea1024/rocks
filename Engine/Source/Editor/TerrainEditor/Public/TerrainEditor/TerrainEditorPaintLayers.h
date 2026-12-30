#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Terrain/Layers/TerrainPaintLayerBlend.h>
#include <TerrainTools/World/TerrainPaintLayerSource.h>

namespace rocks {

namespace editor {
class EditorWorldServices;
} // namespace editor

// 에디터의 칠 layer 섞기 값 원천이다(Docs/Design/Terrain 5.7절 TN2d4c3 — UE의 layer info
// TSoftObjectPtr::LoadSynchronous 자리). 병합 처리(TerrainWorldMerge::Process)가 칠 layer를 물으면
// 편집 World 서비스 목록으로 layer info 에셋(TerrainLayerInfo)을 열어 TerrainLayerInfo::
// MakePaintLayerBlend로 답한다. 구멍 layer(EngineTerrainHoleLayerId)도 같은 길이다(/Engine 마운트의
// 엔진 콘텐츠).
//
// 값을 기억해 두지 않는다: 패키지 handle은 세대를 검사하므로(닫힌 패키지는 해석이 실패한다) 부를
// 때마다 OpenAsset을 부른다(열린 패키지면 찾기만 한다). 연 패키지는 에셋 세션 패키지 집합이 쥔다.
//
// 사용 예(편집 World 서비스가 처리기에 빌려준다):
//   TerrainEditorPaintLayers paintLayers(services);
//   TerrainEditorMerge merge(world, history, paintLayers, collision, modulation, meshes);
//
// 수명: services를 빌리고 그보다 먼저 부순다. 게임 스레드 전용이고, 서비스 목록이 열 수 있는
// 자리(서비스 콜백 — ended 안 제외, 기록부 구독자·닫기 직전 통지·편집 관찰자, 기록 없는 편집 구간
// 안)에서 부른다.
class ROCKS_TERRAINEDITOR_API TerrainEditorPaintLayers final : public TerrainPaintLayerSource {
public:
    explicit TerrainEditorPaintLayers(editor::EditorWorldServices& services) noexcept
        : services_(services) {
    }

    TerrainEditorPaintLayers(const TerrainEditorPaintLayers&) = delete;
    TerrainEditorPaintLayers& operator=(const TerrainEditorPaintLayers&) = delete;

    // layerInfo 패키지를 열고 대표 에셋(이름이 빈 자식)의 섞기 값을 out에 쓴다. 로그를 남기지
    // 않는다(병합이 layer와 오류를 Error로 남긴다). 오류: OpenAsset의 오류(열린 World 없음
    // NotReady, ended 안 Busy, 없는 id NotFound 등), 대표 에셋 찾기의 오류(없으면 NotFound), 대표가
    // TerrainLayerInfo가 아님 InvalidArgument, MakePaintLayerBlend의 오류(범위 밖 InvalidArgument).
    // 실패하면 out을 바꾸지 않는다.
    Result<void> Find(const AssetId& layerInfo, TerrainPaintLayerBlend& out) noexcept override;

private:
    editor::EditorWorldServices& services_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
