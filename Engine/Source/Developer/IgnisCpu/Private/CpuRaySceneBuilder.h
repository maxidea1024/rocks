#pragma once

#include <Core/CancelToken.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <IgnisCore/Scene/BakeScene.h>
#include <IgnisCpu/CpuBackendOptions.h>

#include "CpuMeshPart.h"
#include "EmbreeHandle.h"

namespace rocks::ignis {

// 굽기 장면으로 Embree 장면을 만든다(Docs/Design/Ignis 14.10.11절). 메시 BVH 하나는 스레드 하나가
// 만들므로 BVH 모양이 스레드 수와 무관하다.
class CpuRaySceneBuilder {
public:
    CpuRaySceneBuilder(const BakeScene& scene, const CpuBackendOptions& options,
                       const CancelToken& cancel, Allocator& allocator) noexcept
        : scene_(scene), options_(options), cancel_(cancel), allocator_(allocator),
          parts_(allocator), instanceParts_(allocator) {
    }

    // 한 번만 부른다. RunWithDeterministicFloatingPoint 안에서 부른다.
    ErrorCode Build() noexcept;

    // Build가 성공한 뒤 소유권을 넘긴다. 장면을 장치보다 먼저 놓아야 한다.
    RTCScene DetachScene() noexcept {
        return root_.Detach();
    }

    RTCDevice DetachDevice() noexcept {
        return device_.Detach();
    }

private:
    ErrorCode OpenDevice() noexcept;
    // 쓸 메시와 인스턴스를 고른다.
    ErrorCode PlanParts() noexcept;
    ErrorCode BuildParts() noexcept;
    ErrorCode BuildPart(CpuMeshPart& part) noexcept;
    ErrorCode AddTriangles(const CpuMeshPart& part, RTCScene target) noexcept;
    ErrorCode BuildRoot() noexcept;
    ErrorCode AddInstance(uint32 instance) noexcept;
    ErrorCode NewScene(EmbreeScene& out) noexcept;
    // Embree가 BVH를 만드는 중에 부른다. 거짓이면 Embree가 RTC_ERROR_CANCELLED로 끝낸다.
    static bool ContinueBuild(void* user, double fraction) noexcept;

    const BakeScene& scene_;
    const CpuBackendOptions& options_;
    const CancelToken& cancel_;
    Allocator& allocator_;
    // 나머지 핸들보다 나중에 놓이도록 먼저 둔다.
    EmbreeDevice device_;
    Array<CpuMeshPart> parts_;
    // 인스턴스마다 parts_ 번호다. 넣지 않는 인스턴스는 NoCpuMeshPart다.
    Array<uint32> instanceParts_;
    EmbreeScene root_;
};

} // namespace rocks::ignis
