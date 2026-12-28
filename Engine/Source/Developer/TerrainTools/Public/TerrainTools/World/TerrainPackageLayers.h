#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Collision/BodyMaterial.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Terrain/Layers/TerrainPaintLayerBlend.h>
#include <TerrainTools/Collision/TerrainCollisionLayer.h>
#include <TerrainTools/Collision/TerrainCollisionSource.h>
#include <TerrainTools/Display/TerrainLayerColorSource.h>
#include <TerrainTools/World/TerrainLayerHardnessSource.h>
#include <TerrainTools/World/TerrainPaintLayerSource.h>

namespace rocks {

class EditorPackageSet;
class NamePool;

// 병합이 묻는 칠 layer 값과 충돌 값, 편집 표시가 묻는 layer의 표시 색, Erosion이 묻는 layer의
// 단단함을 에디터 패키지로 답하는 소스다(Docs/Design/Terrain 14.7.5절 TN5g1). 편집 World 없이
// 지형을 만들고 고치는 commandlet, 자동화, 절차 생성이 쓴다. 편집 World는
// TerrainEditorPaintLayers와 TerrainEditorCollisionSource를 쓴다.
//
// 물을 때마다 그 에셋의 패키지를 열고(열린 패키지면 찾기만 한다) 대표 에셋을 읽는다. 값을 기억하지
// 않는다. 연 패키지는 packages가 쥔다. 쿠킹한 패키지(AssetManager)로는 답하지 않는다: 충돌의 최소
// weight가 에디터 전용 필드라 쿠킹하면 빠진다.
//
// 사용 예:
//   TerrainPackageLayers layers(project.Packages(), *world.Objects().Names());
//   auto merged = TerrainWorldMerge::Process(world, terrainGuid, layers, layers, world.Access());
//
// 수명: packages와 names를 빌리고 둘보다 먼저 부순다. 스레드: packages의 소유 스레드이자 World의
// 게임 스레드에서만 부른다.
class ROCKS_TERRAINTOOLS_API TerrainPackageLayers final : public TerrainPaintLayerSource,
                                                          public TerrainCollisionSource,
                                                          public TerrainLayerColorSource,
                                                          public TerrainLayerHardnessSource {
public:
    // names는 섞기 값의 이름을 넣을 pool(지형이 사는 World의 것)이다. packages의 pool과 달라도
    // 된다.
    TerrainPackageLayers(EditorPackageSet& packages, NamePool& names) noexcept
        : packages_(packages), names_(names) {
    }

    TerrainPackageLayers(const TerrainPackageLayers&) = delete;
    TerrainPackageLayers& operator=(const TerrainPackageLayers&) = delete;

    // 다섯 모두 로그를 남기지 않는다(병합이 layer와 오류를 Error로 남긴다). 오류:
    // EditorPackageSet::Open의 오류(색인에 없음 NotFound 등), 대표 에셋이 없음 NotFound, 다른
    // 클래스와 범위 밖 값 InvalidArgument(TerrainLayerReading), 이름을 names에 넣지 못함. 실패하면
    // out을 바꾸지 않는다. 다른 문맥(ObjectAccessScope — 엔진 콜백 안의 World 등)에서 불러도
    // 된다: 읽는 동안만 packages의 문맥으로 바꾼다.
    Result<void> Find(const AssetId& layerInfo, TerrainPaintLayerBlend& out) noexcept override;
    Result<void> FindLayer(const AssetId& layerInfo, TerrainCollisionLayer& out) noexcept override;
    Result<void> FindBodyMaterial(const AssetId& physicalMaterial,
                                  BodyMaterial& out) noexcept override;
    Result<LinearColor> Find(const AssetId& layerInfo) noexcept override;
    Result<float> FindHardness(const AssetId& layerInfo) noexcept override;

private:
    // asset 패키지를 열고 대표 에셋(이름이 빈 자식)을 찾는다.
    Result<ObjectHandle> OpenRepresentative(const AssetId& asset) noexcept;
    // packages의 pool 토큰을 names의 토큰으로 바꾼다.
    Result<Name> ToWorldName(Name name) noexcept;

    EditorPackageSet& packages_;
    NamePool& names_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
