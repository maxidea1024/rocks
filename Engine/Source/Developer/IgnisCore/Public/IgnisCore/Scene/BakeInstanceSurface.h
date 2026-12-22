#pragma once

#include <IgnisCore/Scene/BakeSurfaceChannels.h>
#include <IgnisCore/Scene/BakeSurfaceSampling.h>

namespace rocks {

// 인스턴스 공간 조합을 쓰는 (인스턴스, section) 하나의 표면이다(Docs/Design/Ignis 14.9.5·14.9.9절).
// 있는 채널은 그 조합의 BakeMaterialSurface(blendMode·castShadowAsMasked)가 정한다.
// - sampling Grid: 인스턴스에 라이트맵 할당이 있다. 한 변은 BakeInstanceGridSize(할당
// resolution)이고
//   hit의 라이트맵 UV로 읽는다(SampleBakeSurfaceClamp).
// - sampling Vertex: 할당이 없다. 메시 정점마다 값 하나이고 section이 쓰지 않는 정점은 0이다
//   (SampleBakeSurfaceVertices).
struct BakeInstanceSurface {
    explicit BakeInstanceSurface(Allocator& allocator) noexcept : channels(allocator) {
    }

    // BakeScene::instances 번호와 그 메시의 section 번호다(정렬 키).
    uint32 instance = 0;
    uint32 section = 0;
    BakeSurfaceSampling sampling = BakeSurfaceSampling::Grid;
    BakeSurfaceChannels channels;
};

} // namespace rocks
