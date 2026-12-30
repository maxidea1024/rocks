#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <World/PostProcess/PostProcessSettings.h>
#include <World/PostProcess/PostProcessVolumeTypes.h>

namespace rocks {

class World;

// 볼륨 정렬 순서다(UE PostProcessVolumeLess — World.cpp:10422): priority 오름차순 → unbound 먼저 →
// size 큰 것 먼저. 앞이면 참이다(마지막 동점은 BlendPostProcessVolumes가 handle 순으로 푼다).
ROCKS_WORLD_API bool PostProcessVolumeLess(const PostProcessVolumeProperties& first,
                                           const PostProcessVolumeProperties& second) noexcept;

// 볼륨 하나의 가중치다(UE DoPostProcessVolume — World.cpp:10697): 꺼졌으면 0, Clamp(blendWeight, 0,
// 1)에서 시작해 bounded면 거리 d로 d < 0·d > blendRadius는 0, blendRadius ≥ 1이면 × (1 − d /
// blendRadius)다. 결과가 [0, 1] 밖이면 0이다(UE ensure 뒤 0).
ROCKS_WORLD_API float PostProcessVolumeWeight(const PostProcessVolumeProperties& properties,
                                              const PostProcessEncompass& encompass) noexcept;

// view 하나에 차례로 섞을 후처리 층이다. weight는 (0, 1]이다.
// - 볼륨 층은 source(PostProcessComponent)만 채운다. 숫자 설정은 섞을 때 그 컴포넌트에서 읽는다.
// - 카메라·camera modifier 층은 이번 프레임에 정한 숫자 설정을 settings로 준다. source는 텍스처와
//   커브만 주고 null이어도 된다. settings가 가리키는 값은 층을 다 쓸 때까지 살아 있어야 한다.
struct PostProcessLayer {
    ObjectHandle source;
    float weight = 0.0f;
    const PostProcessSettings* settings = nullptr;
};

// viewLocation에서 가중치가 있는 볼륨을 섞는 순서대로 layers에 담는다(앞의 내용은 지운다). 숫자
// 설정(BlendPostProcessLayers)과 에셋(WorldIntegration)이 같은 목록을 써서 순서와 가중치가 같다.
// 정렬 목록도 layers의 할당기를 쓴다. 오류(layers는 빈다): OutOfMemory, 비유한
// viewLocation(InvalidArgument).
ROCKS_WORLD_API Result<void> CollectPostProcessLayers(World& world, const Vec3d& viewLocation,
                                                      Array<PostProcessLayer>& layers) noexcept;

// 층의 숫자 설정(layer.settings, 없으면 source 컴포넌트의 값)을 차례로 settings에 섞고 표지를
// 합친다. 사라진 원천은 건너뛴다.
ROCKS_WORLD_API void BlendPostProcessLayers(World& world, Span<const PostProcessLayer> layers,
                                            PostProcessSettings& settings) noexcept;

// World의 등록된(Initialized·Playing) PostProcessComponent를 모두 모아 정렬하고, viewLocation에서의
// 가중치로 차례로 settings를 덮는다(UE AddPostProcessingSettings — World.cpp:10764, Docs/Design/
// EngineRuntime 28.4절). 적용한(가중치 > 0) 볼륨 수를 돌려준다. 적용한 볼륨의 override 표지는
// settings에 OR된다(표지 합 — view 연결이 볼륨이 건드린 필드만 옮긴다). scratch는 정렬 목록에 쓴다.
// 오류: OutOfMemory(settings는 바뀌지 않는다), 비유한 viewLocation(InvalidArgument).
//
// 사용 예(프레임마다 카메라 위치로):
//   PostProcessSettings view;   // 엔진 기본값
//   auto applied = BlendPostProcessVolumes(world, scratch, cameraLocation, view);
//
// 스레드: World의 게임 스레드 전용이다. 다른 World With 콜백 안에서 부르지 않는다.
ROCKS_WORLD_API Result<uint32> BlendPostProcessVolumes(World& world, Allocator& scratch,
                                                       const Vec3d& viewLocation,
                                                       PostProcessSettings& settings) noexcept;

} // namespace rocks
