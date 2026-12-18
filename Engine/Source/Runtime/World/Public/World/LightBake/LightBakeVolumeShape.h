#pragma once

#include <Core/Math/VolumeShape.h>
#include <Base/Types.h>

namespace rocks {

class SceneComponent;

// 굽기 볼륨 역할
// 컴포넌트(LightBakeImportanceVolumeComponent·VolumeLightmapDensityVolumeComponent)의 형상을 얻은
// 결과다(Docs/Design/Ignis 14.8.2절). 굽기 추출은 Ok가 아니면 그 볼륨을 쓰지 않고 진단 IGN028을
// 낸다(detail = 이 값 — 1 부모가 Shape가 아님, 2 형상 실패).
enum class LightBakeVolumeShapeStatus : uint8 {
    Ok = 0,
    ParentNotShape = 1,
    ShapeFailed = 2,
};

// 역할 컴포넌트 role의 부착 부모 ShapeComponent의 world 형상을 shape에 쓴다(PostProcess·리버브
// 존과 같은 역할 컴포넌트 규칙 — 상자·구·캡슐). 부모가 없거나 Shape가 아니면 ParentNotShape,
// 부모의 TryWorldVolumeShape가 실패하면(비유한 변환) ShapeFailed이고 shape는 그대로다. role은
// World에 있어야 한다(World 장부 밖 객체는 ParentNotShape).
//
// 예:
//   VolumeShape shape;
//   if (LightBakeVolumeShapeOf(volume, shape) == LightBakeVolumeShapeStatus::Ok) { ... }
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_WORLD_API LightBakeVolumeShapeStatus LightBakeVolumeShapeOf(const SceneComponent& role,
                                                                  VolumeShape& shape) noexcept;

} // namespace rocks
