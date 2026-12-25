#pragma once

#include <Base/Compiler.h>

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Plume/ParticleBuffer.h>
#include <Plume/PlumeRibbonGeneration.h>
#include <Plume/PlumeRibbonGenerationConfig.h>
#include <Plume/PlumeRibbonGenerationInput.h>
#include <Plume/PlumeRibbonLayout.h>
#include <Plume/PlumeRibbonRendererProperties.h>
#include <PlumeTestFixtures/PlumeHandSystem.h>

#include "PlumeParticleTestRows.h"
#include "PlumeRendererTestScene.h"

// PU7b Ribbon 정점 자료 시험(Docs/Design/Plume/10-Renderers/10.15-Pu7bRibbonVertexData.ko.md
// 10.15.11절)이 함께 쓰는 입자 장면과 비교다. 변수를 더하고 Begin → 값 쓰기 → Finish 순으로
// 버퍼·layout·정점 자료 설정을 만든다.
namespace rocks::plume_ribbon_test {

inline constexpr StringView RibbonLabel = "Hand.Fire";
inline constexpr StringView PositionName = "Particles.Position";
inline constexpr StringView LinkOrderName = "Particles.RibbonLinkOrder";
inline constexpr StringView AgeName = "Particles.NormalizedAge";
inline constexpr StringView WidthName = "Particles.RibbonWidth";
inline constexpr StringView TwistName = "Particles.RibbonTwist";
inline constexpr StringView RibbonIdName = "Particles.RibbonID";
inline constexpr StringView UniqueIdName = "Particles.UniqueID";
inline constexpr StringView U0OverrideName = "Particles.RibbonU0Override";
// 상대 오차와 절대 오차(10.15.11절 — 큰 쪽을 쓴다).
inline constexpr float RelativeTolerance = 1.0e-6f;
inline constexpr float AbsoluteTolerance = 1.0e-6f;

// 상대·절대 오차 중 큰 쪽 안이면 참이다.
inline bool Near(float actual, float expected) noexcept {
    const float allowed = math::Max(AbsoluteTolerance, RelativeTolerance * math::Abs(expected));
    return math::Abs(actual - expected) <= allowed;
}

inline bool NearVec(const Vec3& actual, const Vec3& expected) noexcept {
    return Near(actual.x, expected.x) && Near(actual.y, expected.y) && Near(actual.z, expected.z);
}

// 행 만들기(ParticleRows)에 Ribbon 렌더러·layout·정점 자료 설정을 더한 장면이다.
struct RibbonParticles {
    RibbonParticles() noexcept
        : ribbon(plume_hand_test::TestAllocator()), layout(plume_hand_test::TestAllocator()) {
    }

    void Add(StringView name, PlumeTypeId type) noexcept {
        rows.Add(name, type);
        ready = ready && rows.ready;
    }

    void Begin(int32 count) noexcept {
        rows.Begin(count);
        ready = ready && rows.ready;
    }

    void Floats(StringView name, uint32 component, Span<const float> values) noexcept {
        rows.Floats(name, component, values);
        ready = ready && rows.ready;
    }

    // half 변수 name의 첫 열에 values를 쓴다.
    void Halves(StringView name, Span<const float> values) noexcept {
        rows.Halves(name, 0, values);
        ready = ready && rows.ready;
    }

    void Ints(StringView name, uint32 component, Span<const int32> values) noexcept {
        rows.Ints(name, component, values);
        ready = ready && rows.ready;
    }

    // Particles.Position 행들을 쓴다.
    void Positions(Span<const Vec3> points) noexcept {
        rows.Vec3s(PositionName, points);
        ready = ready && rows.ready;
    }

    // 쓰기를 닫고 지금 ribbon 설정으로 layout·정점 자료 설정을 만든다(설정을 바꾼 뒤 다시 부른다).
    void Finish() noexcept {
        rows.Finish();
        ready = ready && rows.ready &&
                static_cast<bool>(layout.Build(
                    ribbon, rows.layout, plume_renderer_test::FireContext(false), RibbonLabel));
        config = PlumeMakeRibbonGenerationConfig(ribbon, layout);
    }

    const ParticleBuffer& Buffer() const noexcept {
        return *rows.Buffer();
    }

    PlumeRibbonGenerationInput Input() const noexcept {
        return PlumeRibbonGenerationInput(Buffer(), layout, config, ribbon.uv0Settings,
                                          ribbon.uv1Settings);
    }

    PlumeRibbonRendererProperties ribbon;
    plume_particle_rows_test::ParticleRows rows;
    PlumeRibbonLayout layout;
    PlumeRibbonGenerationConfig config;
    bool ready = true;
};

} // namespace rocks::plume_ribbon_test
