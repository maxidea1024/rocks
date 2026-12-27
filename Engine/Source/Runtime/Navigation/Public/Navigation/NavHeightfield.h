#pragma once

#include <Base/Types.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SharedPtr.h>
#include <World/Physics/HeightfieldData.h>

namespace rocks {

// navmesh 입력 heightfield 하나다(Docs/Design/Navigation 11.2절 NV11a — UE FNavHeightfieldSamples).
// 삼각형으로 펴지 않고 샘플을 공유한다. tile을 짓는 worker가 그 tile 안 칸만 삼각형으로 바꾸므로 큰
// 지형도 모으는 비용이 작다. NavGeometry::AddHeightfield로 만든다(직접 채우면 검사를 건너뛴다).
//
// 사용 예:
//   geometry.AddHeightfield(samples, Transform::Identity(), componentToWorld);
//
// 스레드: samples는 넘긴 뒤 바꾸지 않는 값이라 여러 스레드가 함께 읽어도 된다.
struct NavHeightfield {
    SharedPtr<HeightfieldData> samples;
    // 충돌 원소의 center·rotation이다(scale 1).
    Transform elementToComponent;
    Transform toWorld;
    // 원소 공간 상자(cm)다. 구멍 칸도 든다.
    Box<double> localBounds;
    // 표면 아래를 채울지다(11.3절).
    bool fillUnderneath = false;

    // 원소 공간 점의 월드 점이다.
    Vec3d ToWorld(const Vec3d& local) const noexcept {
        return toWorld.TransformPoint(elementToComponent.TransformPoint(local));
    }

    // 샘플 (x, y)의 월드 점이다(범위 안이어야 한다).
    Vec3d WorldSample(uint32 x, uint32 y) const noexcept {
        const usize index = static_cast<usize>(y) * samples->sampleCount + x;
        const double height =
            (static_cast<double>(samples->heights[index]) - HeightfieldZeroHeight) *
            samples->sampleScale.z;
        return ToWorld(Vec3d(x * samples->sampleScale.x, y * samples->sampleScale.y, height));
    }

    // 칸 (x, y)가 구멍인지다(범위 안이어야 한다).
    bool IsHole(uint32 x, uint32 y) const noexcept {
        const usize index = static_cast<usize>(y) * (samples->sampleCount - 1) + x;
        return !samples->cellMaterials.IsEmpty() &&
               samples->cellMaterials[index] == HeightfieldHoleMaterial;
    }
};

} // namespace rocks
