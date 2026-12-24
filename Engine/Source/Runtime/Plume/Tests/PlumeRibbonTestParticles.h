#pragma once

#include <Base/Compiler.h>

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Plume/ParticleBuffer.h>
#include <Plume/ParticleSet.h>
#include <Plume/PlumeDataSetLayout.h>
#include <Plume/PlumeRibbonGeneration.h>
#include <Plume/PlumeRibbonGenerationConfig.h>
#include <Plume/PlumeRibbonGenerationInput.h>
#include <Plume/PlumeRibbonLayout.h>
#include <Plume/PlumeRibbonRendererProperties.h>
#include <PlumeTestFixtures/PlumeHandSystem.h>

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

struct RibbonParticles {
    RibbonParticles() noexcept
        : ribbon(plume_hand_test::TestAllocator()), layout(plume_hand_test::TestAllocator()) {
    }

    // 변수를 더한다(Begin 전).
    void Add(StringView name, PlumeTypeId type) noexcept {
        ready = ready && static_cast<bool>(particles.AddVariable(name, type));
    }

    // rows행 쓰기를 연다.
    void Begin(int32 rows) noexcept {
        count = rows;
        ready = ready && static_cast<bool>(set.Init(particles)) &&
                static_cast<bool>(set.BeginSimulate()) && static_cast<bool>(set.Allocate(rows));
        open = ready;
    }

    // 변수 name의 서술을 variable에 둔다(없거나 쓰는 중이 아니면 ready 거짓과 거짓).
    bool Variable(StringView name, usize rows, PlumeDataSetVariable& variable) noexcept {
        auto found = particles.FindVariable(name);
        if (!open || !found || rows != static_cast<usize>(count)) {
            ready = false;
            return false;
        }

        variable = particles.Variable(found.Value());
        return true;
    }

    // float 변수 name의 component 열에 values를 쓴다.
    void Floats(StringView name, uint32 component, Span<const float> values) noexcept {
        PlumeDataSetVariable variable;
        if (!Variable(name, values.Size(), variable)) {
            return;
        }

        float* column = set.DestinationData()->FloatComponent(variable.floatStart + component);
        for (usize row = 0; row < values.Size(); ++row) {
            column[row] = values[row];
        }
    }

    // half 변수 name의 첫 열에 values를 binary16으로 쓴다.
    void Halves(StringView name, Span<const float> values) noexcept {
        PlumeDataSetVariable variable;
        if (!Variable(name, values.Size(), variable)) {
            return;
        }

        uint16* column = set.DestinationData()->HalfComponent(variable.halfStart);
        for (usize row = 0; row < values.Size(); ++row) {
            column[row] = platform::PlatformMath::FloatToHalf(values[row]);
        }
    }

    // int 변수 name의 component 열에 values를 쓴다.
    void Ints(StringView name, uint32 component, Span<const int32> values) noexcept {
        PlumeDataSetVariable variable;
        if (!Variable(name, values.Size(), variable)) {
            return;
        }

        int32* column = set.DestinationData()->Int32Component(variable.int32Start + component);
        for (usize row = 0; row < values.Size(); ++row) {
            column[row] = values[row];
        }
    }

    // Particles.Position 행들을 쓴다.
    void Positions(Span<const Vec3> points) noexcept {
        PlumeDataSetVariable variable;
        if (!Variable(PositionName, points.Size(), variable)) {
            return;
        }

        ParticleBuffer& buffer = *set.DestinationData();
        for (usize row = 0; row < points.Size(); ++row) {
            buffer.FloatComponent(variable.floatStart)[row] = points[row].x;
            buffer.FloatComponent(variable.floatStart + 1)[row] = points[row].y;
            buffer.FloatComponent(variable.floatStart + 2)[row] = points[row].z;
        }
    }

    // 쓰기를 닫고 지금 ribbon 설정으로 layout·정점 자료 설정을 만든다(설정을 바꾼 뒤 다시 부른다).
    void Finish() noexcept {
        if (open) {
            set.SetDestinationCount(count);
            set.EndSimulate();
            open = false;
        }

        ready =
            ready && static_cast<bool>(layout.Build(
                         ribbon, particles, plume_renderer_test::FireContext(false), RibbonLabel));
        config = PlumeMakeRibbonGenerationConfig(ribbon, layout);
    }

    const ParticleBuffer& Buffer() const noexcept {
        return *set.CurrentData();
    }

    PlumeRibbonGenerationInput Input() const noexcept {
        return PlumeRibbonGenerationInput(Buffer(), layout, config, ribbon.uv0Settings,
                                          ribbon.uv1Settings);
    }

    PlumeRibbonRendererProperties ribbon;
    PlumeDataSetLayout particles;
    ParticleSet set;
    PlumeRibbonLayout layout;
    PlumeRibbonGenerationConfig config;
    int32 count = 0;
    bool ready = true;
    bool open = false;
};

} // namespace rocks::plume_ribbon_test
