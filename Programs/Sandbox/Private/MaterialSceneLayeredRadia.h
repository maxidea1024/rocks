#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <RenderData/RenderIds.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/RendererSystemSettings.h>

// 장면 LG(다층 표면의 Radia 간접광 — Docs/Design/LayeredSurface 14.8절)다. 장면 RG의 방을 다층
// 저장으로 그리고, 바닥이나 벽의 머티리얼만 바꾼 장면 색을 프레임 사이로 평균해 견준다.
//
// 바닥은 거리장과 카드에 없어 방의 빛을 바꾸지 않는다. 그래서 두 slab을 가로로 섞은 바닥의 색은
// slab을 따로 그린 색의 무게 합이다. slab의 거칠기가 달라 하나는 반사를 추적하고 하나는 거친 반사를
// 읽는다. closure를 하나만 구하면 합에서 벗어난다.
//
// 벽은 카드로 방을 비춘다. 튕긴 빛은 카드의 색에 비례하므로, 벽을 바꾼 바닥의 색도 무게 합을
// 따른다.
namespace sandbox {

inline constexpr rocks::render::RenderSceneId LayeredRadiaSceneId{77, 1, 0};

// 견주는 그림이다. 순서대로 그린다.
enum class LayeredRadiaImage : rocks::uint8 {
    FloorA,
    FloorB,
    FloorMix,
    // 같은 바닥을 첫 closure의 빛만으로 그린다(render.radia.layered_closures = 1).
    FloorMixFirstOnly,
    WallA,
    WallB,
    WallMix,
    // B가 일부를 덮은 A다. 카드는 가로로 섞은 것과 같은 꼴의 합이다.
    WallCoat,
    Count
};

// 바닥과 벽에 거는 머티리얼이다.
enum class LayeredRadiaMaterial : rocks::uint8 {
    Lit,
    A,
    B,
    Mix,
    Coat
};

struct LayeredRadiaStep {
    LayeredRadiaImage image = LayeredRadiaImage::FloorA;
    LayeredRadiaMaterial floor = LayeredRadiaMaterial::Lit;
    LayeredRadiaMaterial wall = LayeredRadiaMaterial::Lit;
    // 장면 색을 평균에 더하는 몇 번째 프레임인가다(1부터 센다). 0이면 빛이 쌓이기를 기다린다.
    rocks::uint32 averaged = 0;
};

rocks::uint32 LayeredRadiaSceneFrames() noexcept;
LayeredRadiaStep LayeredRadiaSceneStepOf(rocks::uint32 frame) noexcept;
rocks::render::ViewDesc MakeLayeredRadiaSceneView() noexcept;
rocks::render::RendererSystemSettings
LayeredRadiaSceneSettings(const LayeredRadiaStep& step) noexcept;

using LayeredRadiaSceneCheck = void (*)(bool, const char*) noexcept;

// 그림마다의 평균이다.
//
// 사용 예:
//   LayeredRadiaSceneImages images(allocator);
//   ... 프레임마다: if (step.averaged > 0) images.Add(step, color);
//   CheckLayeredRadiaScene(images, &Check);
class LayeredRadiaSceneImages {
public:
    explicit LayeredRadiaSceneImages(rocks::Allocator& allocator) noexcept : average_(allocator) {
    }

    // color는 후처리 앞의 장면 색(RGBA16Float, 줄 사이 빈 곳 없음)이다. 크기가 다르거나 메모리가
    // 모자라면 false다.
    bool Add(const LayeredRadiaStep& step, const rocks::Array<rocks::uint8>& color) noexcept;
    // 더한 적이 있는 그림의 화소만 묻는다.
    rocks::Vec3d At(LayeredRadiaImage image, rocks::usize pixel) const noexcept;

private:
    rocks::Array<rocks::Vec3d> average_;
};

// 모든 그림을 더한 뒤에 부른다.
void CheckLayeredRadiaScene(const LayeredRadiaSceneImages& images,
                            LayeredRadiaSceneCheck check) noexcept;

} // namespace sandbox
