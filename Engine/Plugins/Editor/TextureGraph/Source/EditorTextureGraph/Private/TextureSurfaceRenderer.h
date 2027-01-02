#pragma once

#include "TextureSurfaceSlots.h"

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <TextureGraphTools/TextureImage.h>

namespace rocks {

class WorkerScheduler;

} // namespace rocks

namespace rocks::editor {

// 텍스처를 입힐 도형이다.
enum class TextureSurfaceShape : uint8 {
    Sphere,
    Cube,
    Cylinder,
    Plane
};

// 도형을 보는 카메라다. 도형의 가운데를 돌며 본다.
struct TextureSurfaceView {
    TextureSurfaceShape shape = TextureSurfaceShape::Sphere;
    // 라디안이다. pitch는 위에서 내려다보는 각이고 -1.5–1.5로 자른다.
    float yaw = 0.6f;
    float pitch = 0.35f;
    // 도형의 가운데에서 카메라까지다. 도형의 크기는 반지름 1쯤이다.
    float distance = 3.6f;
    // 도형 한 면에 그림을 잇는 횟수다.
    float tiling = 1.0f;
    // 화소마다 가로와 세로로 나눠 보는 횟수다. 2면 가장자리가 부드럽고 네 배 느리다.
    uint32 samples = 1;
};

// 표면의 값이다. null인 자리는 기본값(회색, 평평함, 거칠기 0.5, 비금속, 가려지지 않음, 빛나지
// 않음)이다.
struct TextureSurfaceMaps {
    struct Map {
        const texturegraph::TextureImage* image = nullptr;
        uint8 channel = 0;
    };

    Map slots[TextureSurfaceSlotCount];
};

// 텍스처를 입힌 도형을 CPU로 그린다(Docs/Design/TextureGraph.ko.md 7.3절). 저장하지 않은 그래프의
// 결과를 에셋과 머티리얼 없이 바로 본다. 화소마다 시선과 도형이 만나는 곳을 구해, 방향광 하나와
// 하늘 빛의 금속/거칠기 모델로 밝힌다. 노멀은 초록이 아래쪽(DirectX)이다.
//
// 결과는 톤을 맞춘 선형 색이고 알파는 1이다. scheduler가 있으면 행을 worker에 나눈다. 오류: 크기 0
// InvalidArgument, 할당 실패, ParallelFor의 오류.
//
// 사용 예:
//   TextureSurfaceMaps maps;
//   maps.slots[static_cast<usize>(TextureSurfaceSlot::BaseColor)] = {.image = &color};
//   auto drawn = DrawTextureSurface(allocator, scheduler, {}, maps, 512, 512, image);
Result<void> DrawTextureSurface(Allocator& allocator, WorkerScheduler* scheduler,
                                const TextureSurfaceView& view, const TextureSurfaceMaps& maps,
                                uint32 width, uint32 height,
                                texturegraph::TextureImage& out) noexcept;

} // namespace rocks::editor
