#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector4.h>
#include <RenderData/RenderLightDesc.h>

namespace rocks::render {

// 그림자 묶음 하나의 view들에서 구운 그림자 mask를 읽지 않는 화소를 낼 수 있는 것들이다(30.6.6절
// RS7e2c). Renderer::CollectUnmaskedReceivers가 묶음마다 한 번 채운다.
struct UnmaskedReceivers {
    explicit UnmaskedReceivers(Allocator& allocator) noexcept : spheres(allocator) {
    }

    // 이 광원의 빛을 받을 수 있는 것이 있는가다.
    bool MayReceive(const RenderLightDesc& light) const noexcept;

    // 자리를 가리지 않고 받는 것(지형, 이종 볼륨, voxel 주입)이 있다.
    bool isEverywhere = false;
    // 볼륨 안개를 그린다. 볼륨 그림자를 켠 광원만 받는다.
    bool hasVolumetricFog = false;
    // 보이는 물체들의 world bounds 구(xyz 중심, w 반경)다.
    Array<Vec4d> spheres;
};

} // namespace rocks::render
