#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/LightGrid.h>
#include <Renderer/VirtualShadowMaskBits.h>
#include <ShaderCore/ShaderParameterTypes.h>
#include <TestSupport/Test.h>

// 지역 광원의 화면 마스크를 묶고 푸는 식(Docs/Design/VirtualShadows 6.1절)을 본다.
namespace rocks::render::virtual_shadow_mask_bits_tests {

using namespace virtual_shadow_mask;

// 묶은 값의 평균은 묶기 전의 값이다. 잡음이 고르게 256칸이면 1/256 안에서 같다.
TEST(VirtualShadowMaskBits_AverageKeepsTheShadow) {
    constexpr uint32 Steps = 256;
    for (uint32 value = 0; value <= 200; ++value) {
        const double shadow = value / 200.0;
        double sum = 0.0;
        for (uint32 step = 0; step < Steps; ++step) {
            Packed packed;
            Pack(packed, value % Slots, shadow, (step + 0.5) / Steps);
            sum += Unpack(packed, value % Slots);
        }

        CHECK(math::Abs(sum / Steps - shadow) <= 1.0 / Steps);
    }
}

// 완전히 밝거나 어두운 화소에는 잡음이 없다.
TEST(VirtualShadowMaskBits_EndsAreExact) {
    constexpr double Noises[] = {0.0, 0.002, 0.5, 0.998, 0.999999};
    for (const double noise : Noises) {
        CHECK(Quantize(0.0, noise) == 0);
        CHECK(Quantize(1.0, noise) == SlotMax);
        CHECK(Quantize(-1.0, noise) == 0);
        CHECK(Quantize(2.0, noise) == SlotMax);
    }
}

// 열여섯 자리는 서로 섞이지 않고, 채널은 16 bit를 넘지 않는다.
TEST(VirtualShadowMaskBits_SlotsAreIndependent) {
    RandomStream random(61);
    for (uint32 round = 0; round < 500; ++round) {
        Packed packed;
        uint32 wanted[Slots] = {};
        const uint32 count = random.NextUInt32Below(Slots + 1);
        for (uint32 slot = 0; slot < count; ++slot) {
            const double shadow = random.NextFloat01();
            const double noise = random.NextFloatInRange(0.0f, 0.99f);
            wanted[slot] = Quantize(shadow, noise);
            Pack(packed, slot, shadow, noise);
        }

        for (uint32 slot = 0; slot < Slots; ++slot) {
            CHECK(BitsAt(packed, slot) == wanted[slot]);
        }

        for (const uint32 channel : packed.channels) {
            CHECK(channel <= 0xFFFFu);
        }
    }
}

// 가상 그림자가 있고 광선 추적 층이 없는 광원만 자리를 쓴다. 접촉 그림자의 bit는 상관없다.
TEST(VirtualShadowMaskBits_CountsVirtualLightsOnly) {
    RenderLightDesc light;
    light.kind = RenderLightKind::Point;
    light.attenuationRadius = 100.0;
    light.castShadows = true;
    shader::ShaderFloat4 cells[ForwardLightFloat4Count] = {};
    PackForwardLightData(light, Vec3d(0.0, 0.0, 0.0), cells, true);
    float& views = cells[ForwardLightShadowRow].y;
    constexpr uint32 ContactRow = 9;
    float& contact = cells[ContactRow].w;
    for (uint32 bit = 0; bit < 2; ++bit) {
        contact = static_cast<float>(bit);
        views = 0.0f;
        CHECK(!TakesSlot(views, contact));
        // 그림자 atlas의 광원이다.
        views = 6.0f;
        CHECK(!TakesSlot(views, contact));
        views = ForwardLightVirtualShadowValue(0);
        CHECK(TakesSlot(views, contact));
        views = ForwardLightVirtualShadowValue(4000);
        CHECK(TakesSlot(views, contact));
        // 광선 추적 마스크의 첫 층과 뒤의 층이다.
        contact = static_cast<float>(bit + 2);
        CHECK(!TakesSlot(views, contact));
        contact = static_cast<float>(bit + 14);
        CHECK(!TakesSlot(views, contact));
    }
}

} // namespace rocks::render::virtual_shadow_mask_bits_tests
