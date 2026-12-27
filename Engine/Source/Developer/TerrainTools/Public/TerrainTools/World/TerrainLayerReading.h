#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Collision/BodyMaterial.h>
#include <Core/Math/Color.h>
#include <Core/Result.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>
#include <Terrain/Layers/TerrainPaintLayerBlend.h>
#include <TerrainTools/Collision/TerrainCollisionLayer.h>

namespace rocks {

class ObjectRegistry;

// 연 에셋에서 병합이 묻는 값을 읽는다(Docs/Design/Terrain 14.7.5절 TN5g1). 칠 layer 소스
// (TerrainPaintLayerSource)와 충돌 소스(TerrainCollisionSource)를 에셋으로 답하는 구현이 함께 쓴다:
// 편집 World의 TerrainEditorPaintLayers·TerrainEditorCollisionSource와 편집 World가 없는
// TerrainPackageLayers. 에셋을 여는 것은 부르는 쪽 몫이다.
//
// 사용 예(Find 구현):
//   auto package = packages.Open(layerInfo);
//   auto asset = packages.Registry().FindChild(packages.Access(), package.Value(), StringView());
//   return TerrainLayerReading::ReadBlend(packages.Registry(), packages.Access(), asset.Value(),
//                                         out);
//
// 오류: 객체가 그 클래스가 아니면 InvalidArgument, 객체나 참조를 풀지 못하면 그 오류다. 실패하면
// out을 바꾸지 않는다. 스레드: registry의 소유 스레드에서만 부른다.
struct ROCKS_TERRAINTOOLS_API TerrainLayerReading {
    // layer info의 섞기 값이다(TerrainLayerInfo::MakePaintLayerBlend와 그 오류). 이름은 registry의
    // 이름 pool 토큰이다.
    static Result<void> ReadBlend(ObjectRegistry& registry, const ObjectAccessContext& access,
                                  ObjectHandle layerInfo, TerrainPaintLayerBlend& out) noexcept;

    // layer info의 충돌 값이다: 최소 weight와 물리 재질 id(없으면 빈 id). 물리 재질 참조가 그
    // 패키지의 대표 에셋이 아니거나 layer info의 값이 범위 밖이면(Validate) InvalidArgument다.
    static Result<void> ReadCollision(ObjectRegistry& registry, const ObjectAccessContext& access,
                                      ObjectHandle layerInfo, TerrainCollisionLayer& out) noexcept;

    // layer info의 표시 색이다(layerUsageDebugColor — Layer Usage 보기 모드, 7.8.3절).
    static Result<LinearColor> ReadUsageColor(ObjectRegistry& registry,
                                              const ObjectAccessContext& access,
                                              ObjectHandle layerInfo) noexcept;

    // layer info의 단단함이다(hardness — Erosion 도구, 8.9.5절). 값이 0–1 밖이면 InvalidArgument다.
    static Result<float> ReadHardness(ObjectRegistry& registry, const ObjectAccessContext& access,
                                      ObjectHandle layerInfo) noexcept;

    // 물리 재질의 값이다(ReadPhysicalBodyMaterial과 같다). 다른 클래스는 InvalidArgument, 값이
    // 물리의 범위 밖이면 CorruptData다.
    static Result<void> ReadBodyMaterial(ObjectRegistry& registry,
                                         const ObjectAccessContext& access,
                                         ObjectHandle physicalMaterial, BodyMaterial& out) noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
