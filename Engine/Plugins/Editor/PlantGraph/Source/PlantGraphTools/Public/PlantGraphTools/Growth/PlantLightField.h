#pragma once

#include <Base/Types.h>
#include <Core/CancelToken.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <PlantGraphTools/Growth/PlantMesh.h>
#include <Task/WorkerScheduler.h>

// 눈이 받는 빛의 계산이다(Docs/Design/Foliage 16.4절 — UE PVLightDetection). 하늘 전체가 빛이고
// 위쪽이 밝다.
namespace rocks::plant {

// 빛을 가리는 가지의 한 마디다. 마개가 없는 원기둥이다. 길이와 굵기는 cm다.
struct PlantShadowSegment {
    Vec3 start;
    Vec3 end;
    float radius = 0.0f;
    // 이 번호의 가지에 난 눈은 가리지 않는다. 0이면 모두 가린다.
    uint32 branch = 0;
};

// 빛을 가리는 메시 하나다. 잎이면 난 가지의 번호를, 장애물이면 0을 넣는다.
struct PlantShadowMesh {
    // PlantLightField보다 오래 살고, 그동안 다시 만들지 않는다(범위를 미리 재 둔다).
    const PlantMesh* mesh = nullptr;
    Transform3d placement;
    uint32 branch = 0;
};

struct PlantLightBud {
    Vec3 position;
    uint32 branch = 0;
};

// 눈 하나가 받은 빛이다.
struct PlantBudExposure {
    // 트인 하늘이 약 0.5이고, 모든 쪽이 막히면 0이다.
    float available = 0.0f;
    // 가장 밝은 쪽이다. 빛이 드는 쪽이 지평선 위에 없으면 위쪽이다.
    Vec3 optimal = Vec3(0.0f, 0.0f, 1.0f);
    // 가린 것들의 반대쪽이다. 가린 것이 없으면 optimal이다.
    Vec3 suboptimal = Vec3(0.0f, 0.0f, 1.0f);

    bool operator==(const PlantBudExposure& other) const noexcept = default;
};

// 가리는 것들을 모아 두고 눈마다 방향 64개로 광선을 쏜다. 맞으면 되비쳐 세 번까지 간다. 결과는 눈과
// 가리는 것들로만 정해진다: 스레드의 수, 나무 안쪽의 구조, 함께 잰 다른 눈과 상관없이 비트까지
// 같다.
//
// 사용 예:
//   PlantLightField field(allocator);
//   if (auto built = field.Build(segments, meshes); !built) { return built; }
//   if (auto measured = field.Measure(buds, exposures, scheduler, cancel); !measured) { ... }
//
// 스레드: 만든 뒤에는 여러 스레드가 함께 잰다.
class PlantLightField {
public:
    static constexpr uint32 RayCount = 64;

    // allocator는 여러 스레드에서 써도 되는 것이어야 한다(ParallelFor.h).
    ROCKS_PLANTGRAPHTOOLS_API explicit PlantLightField(Allocator& allocator) noexcept;
    ROCKS_PLANTGRAPHTOOLS_API ~PlantLightField() noexcept;
    PlantLightField(const PlantLightField&) = delete;
    PlantLightField& operator=(const PlantLightField&) = delete;

    // 앞 내용을 버리고 만든다. 굵기나 길이가 0인 마디, 빈 메시, 크기의 축이 0인 메시는 가리지
    // 않는다. 오류: 유한하지 않거나 1e30 cm보다 먼 값, 음수 굵기면 InvalidArgument, 할당 실패.
    // 실패하면 비어서 모든 눈이 트인 하늘을 본다.
    ROCKS_PLANTGRAPHTOOLS_API Result<void> Build(Span<const PlantShadowSegment> segments,
                                                 Span<const PlantShadowMesh> meshes) noexcept;

    // 눈 하나를 잰다. 위치는 유한해야 한다. 메시의 면에 꼭 놓인 눈은 그 면의 앞쪽에 있는 것이다.
    ROCKS_PLANTGRAPHTOOLS_API PlantBudExposure Measure(const PlantLightBud& bud) const noexcept;

    // 눈마다 재서 같은 자리의 exposures에 넣는다. scheduler가 있으면 나눠서 잰다. 그 scheduler의
    // worker에서 부르면 나뉘지 않는다(ParallelFor.h). 오류: 길이가 다르거나 유한하지 않은 위치면
    // InvalidArgument, 취소되면 Cancelled. 실패하면 exposures는 쓰다 만 것이다.
    ROCKS_PLANTGRAPHTOOLS_API Result<void> Measure(Span<const PlantLightBud> buds,
                                                   Span<PlantBudExposure> exposures,
                                                   WorkerScheduler* scheduler,
                                                   const CancelToken& cancel) const noexcept;

private:
    class Scene;

    Allocator& allocator_;
    UniquePtr<Scene> scene_;
};

} // namespace rocks::plant
