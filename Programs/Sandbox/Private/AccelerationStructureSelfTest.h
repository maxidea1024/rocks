#pragma once

#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// 광선 추적 가속 구조를 장치마다 확인한다(Docs/Design/RayScene 6.3절). BLAS 둘(사각형, 구획 둘인
// 판)을 한 명령으로 빌드하고 인스턴스 셋의 TLAS를 추적해, 광선 여덟의 거리·인스턴스·구획·삼각형·
// 무게·앞뒤 면을 정답과 비교한다.
// - 사각형의 정점을 옮기고 갱신하면 거리만 바뀐다.
// - mask로 가린 인스턴스와 받지 않은 비불투명 후보는 맞지 않는다.
// - 겹친 저장소, AllowUpdate 없는 갱신, 저장소 readback, 잘못된 주소 질의를 거절한다.
// - ray query가 없는 장치는 저장소 생성과 모든 호출이 Unsupported다.
// 실패 수를 돌려준다.
rocks::uint32 RunAccelerationStructureChecks(const char* name, rocks::graphics::Device& device,
                                             rocks::Allocator& allocator) noexcept;

// 장치가 광선의 가장 짧은 거리(RayDesc::TMin)를 지키는지다.
enum class RayNearLimit : rocks::uint8 {
    Kept,
    // 그보다 가까운 삼각형을 맞은 것으로 돌려준다. WARP 10.0.26100.10248이 그렇다.
    Ignored,
    // 검사를 만들거나 읽지 못했다. 까닭은 표준 출력에 적는다.
    Unknown
};

// 구 하나의 안에서 광선을 쏘아 알아낸다(Docs/Design/RayScene 6.3절). 장치의 이름이나 버전으로
// 가르지 않는다. ray query가 있는 장치에서 프레임 밖에 부른다.
RayNearLimit ProbeRayNearLimit(rocks::graphics::Device& device,
                               rocks::Allocator& allocator) noexcept;

} // namespace sandbox
