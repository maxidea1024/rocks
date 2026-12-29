#pragma once

#include "../Private/PlumePortRandInfo.h"
#include "../Private/PlumePortRandom.h"
#include "EnginePlumePortVmRun.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/WeightedAliasTable.h>
#include <Mesh/Common/MeshAliasTableData.h>
#include <PlumeTestFixtures/PlumeHandSystem.h>
#include <PlumeVm/PlumeVmExecution.h>

// 엔진 포트 난수 함수 시험의 기준이다(Docs/Design/Plume/09-DataPorts/
// 09.20.10-Pu8g3EditorTestsDecisions.ko.md "함수 golden" — PUD358, 9.20.6절 난수): 검증된 난수
// 기반(PlumePortDeterministicRand3·PlumeVmRandom01·PlumePortRandRange·PlumePortBarycentric·
// PickWeightedAlias)으로 행마다 난수 차례를 다시 센다. 결정 난수는 행 카운터(실행마다 0부터, 부를
// 때마다 하나), 비결정 난수는 Random01(행, 호출 site + stream × 2²⁰)이다. StaticMesh·SkeletalMesh
// 포트 시험이 같이 쓴다.
namespace rocks::engine_plume_port_vm_test {

inline constexpr int32 DeterministicSeed3 = 3;
inline constexpr int32 NondeterministicSeed3 = -1;
// 외부 함수 Random01의 stream이 site 위 bit를 차지한다(PlumeVmExternalContext::Random01).
inline constexpr uint32 StreamShift = 20;
inline constexpr int32 Seed3s[] = {DeterministicSeed3, NondeterministicSeed3};

// 행마다 다른 RandomInfo다(결정 난수가 행마다 다른 값을 내게).
inline PlumePortRandInfo RowInfo(int32 row, int32 seed3) noexcept {
    return PlumePortRandInfo{row * 31 + 5, 7 - row * 3, seed3};
}

// 한 행의 난수 차례 기준이다(PlumePortRandom과 같은 차례 — 9.20.6절).
struct RefRandom {
    RefRandom(const PlumePortRandInfo& value, int32 rowIndex, uint32 callSite) noexcept
        : info(value), row(static_cast<uint32>(rowIndex)), site(callSite) {
    }

    bool Deterministic() const noexcept {
        return info.seed3 != NondeterministicSeed3;
    }

    float Next() noexcept {
        // 시험 장면의 실행 seed는 0이다.
        const float value = PlumeVmRandom01(0, row, site + (stream << StreamShift));
        ++stream;
        return value;
    }

    Vec3 Rand3() noexcept {
        if (Deterministic()) {
            return PlumePortDeterministicRand3(info, counter++);
        }

        const float x = Next();
        const float y = Next();
        return Vec3(x, y, Next());
    }

    Vec2 Rand2() noexcept {
        if (Deterministic()) {
            const Vec3 value = Rand3();
            return Vec2(value.x, value.y);
        }

        const float x = Next();
        return Vec2(x, Next());
    }

    float Rand() noexcept {
        return Deterministic() ? Rand3().x : Next();
    }

    int32 RandRange(int32 min, int32 max) noexcept {
        return PlumePortRandRange(Rand(), min, max);
    }

    Vec3 Bary() noexcept {
        return PlumePortBarycentric(Rand2());
    }

    // 비교 난수 r1을 먼저, 칸 난수 r0를 다음에 뽑는다(PUD356).
    int32 PickTable(const MeshAliasTableData& table) noexcept {
        const float r1 = Rand();
        const float r0 = Rand();
        return math::PickWeightedAlias(table.probabilities.View(), table.aliases.View(), r0, r1);
    }

    PlumePortRandInfo info;
    uint32 row = 0;
    uint32 site = 0;
    int32 counter = 0;
    uint32 stream = 0;
};

// rows 행의 RandomInfo 입력이다. extra가 있으면 행마다 int 하나(extra[row % 수])를 뒤에 붙인다.
inline Array<uint32> InfoInputs(int32 rows, int32 seed3, Span<const int32> extra = {}) noexcept {
    Array<uint32> inputs(PortVmAllocator());
    for (int32 row = 0; row < rows; ++row) {
        const PlumePortRandInfo info = RowInfo(row, seed3);
        bool pushed = inputs.TryPushBack(static_cast<uint32>(info.seed1)) &&
                      inputs.TryPushBack(static_cast<uint32>(info.seed2)) &&
                      inputs.TryPushBack(static_cast<uint32>(info.seed3));
        if (!extra.IsEmpty()) {
            pushed = pushed && inputs.TryPushBack(static_cast<uint32>(
                                   extra[static_cast<usize>(row) % extra.Size()]));
        }

        plume_hand_test::Need(pushed, "random test inputs ran out of memory");
    }

    return inputs;
}

// 행마다 출력 0이 expected(row, random)인지다.
template <typename Expected>
bool IntRowsMatch(const PortVmResult& result, int32 rows, int32 seed3, Expected expected) noexcept {
    if (!result.ran) {
        return false;
    }

    for (int32 row = 0; row < rows; ++row) {
        RefRandom random(RowInfo(row, seed3), row, result.site);
        if (result.Int(row, 0) != expected(row, random)) {
            return false;
        }
    }

    return true;
}

// χ² 값이다(counts: 칸마다 센 수, weights: 칸마다 기대 비율 — 합으로 나눈다).
inline double ChiSquare(const uint32* counts, const double* weights, uint32 categories,
                        int32 total) noexcept {
    double weightSum = 0.0;
    for (uint32 index = 0; index < categories; ++index) {
        weightSum += weights[index];
    }

    double value = 0.0;
    for (uint32 index = 0; index < categories; ++index) {
        const double expected = static_cast<double>(total) * weights[index] / weightSum;
        const double difference = static_cast<double>(counts[index]) - expected;
        value += difference * difference / expected;
    }

    return value;
}

} // namespace rocks::engine_plume_port_vm_test
