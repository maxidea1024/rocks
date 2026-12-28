#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>

namespace rocks::detail {

// 노드가 목표 하나를 푼 결과다. 자리와 회전은 모두 월드의 것이다.
struct IkGoalRecord {
    Name goal;
    // 비율로 섞기 전의 목표다.
    Vec3d targetPosition = Vec3d::Zero();
    Quatd targetRotation;
    // 솔버가 본 목표다.
    Vec3d position = Vec3d::Zero();
    Quatd rotation;
    // 푼 뒤의 본이다.
    Vec3d bonePosition = Vec3d::Zero();
    // 솔버가 이 목표를 쓰는지다. 꺼졌거나 sourceBone이 메시에 없으면 거짓이다.
    bool isEnabled = true;
    // 아래 둘은 IkGoalRecorder가 채운다.
    const void* node = nullptr;
    double seconds = 0.0;
};

// IK Rig 노드들이 푼 목표의 마지막 기록이다(Docs/Design/IkRig 5.3절). 디버그 표시를 켠
// IkRigComponent가 갖고, IkGoalInput으로 노드에 준다. 노드는 World도 시각도 모르므로 시각은
// 컴포넌트가 주기 전에 적는다.
class ROCKS_IKRIGANIMATION_API IkGoalRecorder {
public:
    // 기록을 그리는 시간(게임 시간의 초)이다. 쉬는 노드와 없어진 메시의 기록이 이만큼 뒤에
    // 사라진다.
    static constexpr double KeptSeconds = 1.0;

    explicit IkGoalRecorder(Allocator& allocator) noexcept;

    // 이제부터 더하는 기록의 시각이다.
    void SetTime(double seconds) noexcept;

    // node가 다시 풀었다. node의 앞 기록과 오래된 기록을 버린다. node는 구별하는 데만 쓰고 읽지
    // 않는다.
    void Begin(const void* node) noexcept;

    // Begin을 부른 노드의 기록을 더한다. 메모리가 없으면 버린다.
    void Add(const IkGoalRecord& record) noexcept;

    void Clear() noexcept;

    // seconds에 아직 그릴 기록인지다.
    static bool IsKept(const IkGoalRecord& record, double seconds) noexcept {
        return seconds - record.seconds <= KeptSeconds;
    }

    Span<const IkGoalRecord> Records() const noexcept {
        return records_.View();
    }

private:
    Array<IkGoalRecord> records_;
    const void* node_ = nullptr;
    double seconds_ = 0.0;
};

} // namespace rocks::detail
