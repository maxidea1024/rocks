#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Error.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// 놓은 식생 하나다(Docs/Design/Foliage 8.4절 — UE FFoliageInstance). 자리와 회전은 칸
// 컴포넌트(FoliageCellComponent) 공간의 값이다. 칸은 작으므로 float로 정밀하다.
//
// 사용 예:
//   FoliageInstance instance;
//   instance.position = Vector3<float>(120.0f, -40.0f, 0.0f);
//   auto added = cell.AddInstances(block, Span<const FoliageInstance>(&instance, 1), ids);
struct FoliageInstance {
    // 법선에 맞춰 기울인 인스턴스다. 바닥이 바뀌면 다시 맞춘다.
    static constexpr uint32 AlignToNormal = 1u << 0;
    // 놓을 때 임의의 yaw를 주지 않은 인스턴스다.
    static constexpr uint32 NoRandomYaw = 1u << 1;
    // 이 코드가 아는 깃발이다.
    static constexpr uint32 KnownFlags = AlignToNormal | NoRandomYaw;
    // 바닥이 없다는 번호다.
    static constexpr uint32 NoBase = NumericLimits<uint32>::Max();
    // 볼륨이 심은 것이 아니라는 번호다.
    static constexpr uint32 NoVolume = NumericLimits<uint32>::Max();

    // 값을 저장할 수 있는지 본다. 식생 번호는 보지 않는다. baseCount는 칸의 바닥 수이고
    // volumeCount는 볼륨 수다. 오류: 유한하지 않은 값, 단위 길이가 아닌 회전, 모르는 깃발, 표 밖의
    // 바닥이나 볼륨 번호는 InvalidArgument다.
    ROCKS_FOLIAGE_API Result<void> Validate(usize baseCount, usize volumeCount) const noexcept;

    friend bool operator==(const FoliageInstance&, const FoliageInstance&) = default;

    // 식생 번호다. 같은 칸의 같은 타입 안에서 겹치지 않고, 지운 번호도 다시 쓰지 않는다. 0은 아직
    // 받지 않았다는 뜻이다.
    uint32 id = 0;
    Vector3<float> position{};
    Quaternion<float> rotation = Quaternion<float>::Identity();
    // 법선에 맞추기 전의 회전이다. 다시 맞출 때 여기서 시작한다.
    Quaternion<float> preAlignRotation = Quaternion<float>::Identity();
    Vector3<float> scale{1.0f, 1.0f, 1.0f};
    // 바닥에서 띄운 높이(cm)다.
    float zOffset = 0.0f;
    uint32 flags = 0;
    // 칸의 바닥 표(FoliageCellComponent::Bases)의 번호다.
    uint32 base = NoBase;
    // 이 식생을 심은 볼륨이다. 칸의 볼륨 표(FoliageCellComponent::Volumes)의 번호다. 손으로 놓은
    // 것이면 NoVolume이다. 다시 뿌리면 그 볼륨의 것만 바뀐다.
    uint32 volume = NoVolume;
};

} // namespace rocks
