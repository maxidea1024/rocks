#pragma once

#include <Base/Types.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>

namespace rocks::editor {

// 소켓 하나에 줄 위치와 회전이다(Docs/Design/MeshEditor 16.7절). socket은 메시의 소켓 번호다.
struct SocketPose {
    uint32 socket = 0;
    Vec3d location{};
    Rotator<double> rotation{};
};

// pose를 메시 공간의 turn만큼 제자리에서 돌린 회전이다. 각마다 앞 각에 가장 가까운 값이라 360°를
// 넘긴 각이 되감기지 않는다(UE FStaticMeshEditorViewportClient::InputWidgetDelta). 쓸 수 없는
// 회전이면 빈 값이다.
Optional<Rotator<double>> TurnSocket(const SocketPose& pose, const Quatd& turn) noexcept;

// 표면에 붙일 때의 회전이다(UE FRotationMatrix::MakeFromYZ): Y축이 normal이고 Z축이 tangent 쪽이다.
// 둘이 나란하면 Z축은 normal에 수직인 아무 방향이다. normal의 길이가 0이면 빈 값이다.
Optional<Rotator<double>> SocketRotationOnSurface(const Vec3d& normal,
                                                  const Vec3d& tangent) noexcept;

} // namespace rocks::editor
