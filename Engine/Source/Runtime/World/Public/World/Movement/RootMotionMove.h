#pragma once

#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;
struct RootMotionModifierContext;

// root motion으로 Actor를 옮기고 돌릴 양이다(World 공간, 이동은 cm).
struct RootMotionMove {
    Vec3d translation;
    // Actor의 회전 앞에 곱한다: 새 회전 = rotation × 지금 회전.
    Quatd rotation = Quatd::Identity();
};

// actor를 움직일 컴포넌트를 찾는다(Docs/Design/AnimationComposition 8.3.1절). root motion을 재생
// 중인 IRootMotionProvider 가운데 Actor의 컴포넌트 목록에서 가장 앞에 있는 것이다. before가 있으면
// 목록에서 그 컴포넌트보다 앞만 본다. 없으면 null이다.
ROCKS_WORLD_API ObjectHandle FindRootMotionProvider(World& world, ObjectHandle actor,
                                                    ObjectHandle before = {}) noexcept;

// provider의 IRootMotionProvider::AdvanceRootMotion을 부른다. provider가 살아 있는
// IRootMotionProvider가 아니면 비어 있다.
ROCKS_WORLD_API Optional<Transform3f> AdvanceRootMotion(World& world, ObjectHandle provider,
                                                        double deltaSeconds) noexcept;

// actor를 옮기기 전에 움직임을 고친다(Docs/Design/MotionWarping 4.1절). Actor의 컴포넌트 목록에서
// 가장 앞의 살아 있는 IRootMotionModifier에 맡긴다. 없으면 이동에 context.translationScale만
// 곱한다. 안에서 게임의 처리기를 부를 수 있으므로, 돌아온 뒤에 Actor와 컴포넌트가 남아 있는지 다시
// 본다.
ROCKS_WORLD_API Transform3f ModifyRootMotion(World& world, ObjectHandle actor,
                                             const RootMotionModifierContext& context,
                                             const Transform3f& motion) noexcept;

// component 공간의 움직임 motion을 World 공간으로 바꾼다(UE ConvertLocalRootMotionToWorld).
// component가 움직인 만큼 Actor가 함께 움직인 것으로 보므로, 메시가 Actor의 root에서 떨어져 있거나
// 돌아가 있어도 맞는다. component의 scale이 이동에 곱해진다. component와 actor는 움직이기 직전의
// World 변환이다.
//
// 사용 예:
//   const RootMotionMove move = ConvertRootMotionToWorld(meshWorld, rootWorld, *motion);
//   location += move.translation;
//   rotation = move.rotation * rotation;
ROCKS_WORLD_API RootMotionMove ConvertRootMotionToWorld(const Transform& component,
                                                        const Transform& actor,
                                                        const Transform3f& motion) noexcept;

} // namespace rocks
