// 머티리얼 해석기 WARP 대조 시험이다(Docs/Design/Ignis 14.9.2절 IG4a2c, 14.9.7절 "WARP 대조"): 경우
// 표의 IR 모듈마다 생성 원문을 D3D12 WARP로 그린 Preview와 CPU 해석기 값을 연산별 오차로 대조한다.
// 경우 표 덮기와 CPU 단독 단언(조립·평가 성공)은 WARP SKIP과 관계없이 돈다.
#include "BakeMaterialWarpCases.h"
#include "BakeMaterialWarpHarness.h"

#include <Core/Memory/SystemAllocator.h>
#include <MaterialCompiler/MaterialIrOp.h>
#include <TestSupport/Test.h>
#include <stdio.h>

using namespace rocks;
namespace bake_material_warp_tests_file {

using namespace rocks::bake_material_warp;

namespace {

using material::IrOp;
using material::IrScalar;

// 원문을 낼 수 있고 굽기가 정확하게 계산하는 연산 95개다. 빠지는 것은 WorldPositionTile(계약
// 연산이라 원문이 없다), SurfaceRef·AttributesRef, Custom 셋, AggregateRef, SparseVolume 넷,
// 굽기 번역이 만들지 않는 가상 텍스처 넷이다.
constexpr uint32 WarpOpCount = 95;
constexpr uint32 ScalarKinds = 5;

bool IsWarpOp(uint32 op) noexcept {
    const bool structureAndMath = op <= static_cast<uint32>(IrOp::Pending) &&
                                  op != static_cast<uint32>(IrOp::WorldPositionTile);
    return structureAndMath || op == static_cast<uint32>(IrOp::AddressDemote) ||
           op == static_cast<uint32>(IrOp::Library) || op == static_cast<uint32>(IrOp::Parameter) ||
           op == static_cast<uint32>(IrOp::CollectionValue) ||
           op == static_cast<uint32>(IrOp::Texture) ||
           op == static_cast<uint32>(IrOp::TextureSample) ||
           op == static_cast<uint32>(IrOp::TextureSize) ||
           op == static_cast<uint32>(IrOp::ResidentTextureMip) ||
           op == static_cast<uint32>(IrOp::SubsurfaceProfile) ||
           op == static_cast<uint32>(IrOp::ToonProfile) ||
           op == static_cast<uint32>(IrOp::SpecularProfile);
}

Span<const WarpCase> (*const Groups[])() noexcept = {
    WarpStructureCases, WarpUnaryCases,   WarpBinaryCases,   WarpTernaryCases, WarpMatrixCases,
    WarpDoubleCases,    WarpLibraryCases, WarpConstantCases, WarpTextureCases};

// 파일 이름에 쓸 수 있는 글자(영숫자·점·밑줄·빼기)만인가다(실패 원문 파일 이름).
bool IsFileNameSafe(StringView name) noexcept {
    if (name.ByteCount() == 0) {
        return false;
    }

    for (usize index = 0; index < name.ByteCount(); ++index) {
        const char c = name.Data()[index];
        const bool letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
        const bool digit = c >= '0' && c <= '9';
        if (!letter && !digit && c != '.' && c != '_' && c != '-') {
            return false;
        }
    }

    return true;
}

} // namespace

// 덮기: 덮어야 할 쌍 테이블이 95개 연산 번호를 모두(그리고 그것만) 담고, 경우 표가 모든 쌍을
// 덮는다. 경우 이름은 겹치지 않고 파일 이름에 쓸 수 있다. 경우의 연산은 모두 WARP 대상이다.
TEST(BakeMaterialWarp_Coverage) {
    bool tableOps[material::IrOpCount] = {};
    for (const WarpCoverage& pair : WarpRequiredCoverage()) {
        const uint32 op = static_cast<uint32>(pair.op);
        REQUIRE(op < material::IrOpCount);
        CHECK(IsWarpOp(op));
        tableOps[op] = true;
    }

    uint32 tableOpCount = 0;
    for (uint32 op = 0; op < material::IrOpCount; ++op) {
        CHECK(tableOps[op] == IsWarpOp(op));
        tableOpCount += tableOps[op] ? 1u : 0u;
    }

    CHECK(tableOpCount == WarpOpCount);

    bool covered[material::IrOpCount][ScalarKinds] = {};
    usize total = 0;
    for (const auto group : Groups) {
        for (const WarpCase& item : group()) {
            const uint32 op = static_cast<uint32>(item.op);
            const uint32 scalar = static_cast<uint32>(item.scalar);
            REQUIRE(op < material::IrOpCount && scalar < ScalarKinds);
            CHECK(IsWarpOp(op));
            CHECK(item.build != nullptr);
            CHECK(IsFileNameSafe(item.name));
            covered[op][scalar] = true;
            ++total;
        }
    }

    for (const WarpCoverage& pair : WarpRequiredCoverage()) {
        const uint32 op = static_cast<uint32>(pair.op);
        const uint32 scalar = static_cast<uint32>(pair.scalar);
        if (!covered[op][scalar]) {
            fprintf(stderr, "  WARP coverage: op %u scalar %u has no case\n", op, scalar);
        }

        CHECK(covered[op][scalar]);
    }

    for (const auto outer : Groups) {
        for (const WarpCase& item : outer()) {
            usize same = 0;
            for (const auto inner : Groups) {
                for (const WarpCase& other : inner()) {
                    same += other.name == item.name ? 1u : 0u;
                }
            }

            CHECK(same == 1);
        }
    }

    CHECK(total > 0);
}

// 대조: 모든 경우가 조립·CPU 평가에 성공하고(SKIP과 관계없이), WARP 값과 연산별 오차 안에서 같다.
TEST(BakeMaterialWarp_Compare) {
    SystemAllocator allocator;
    BakeMaterialWarpHarness harness(allocator);
    usize total = 0;
    uint32 prepareFailures = 0;
    for (const auto group : Groups) {
        const Span<const WarpCase> cases = group();
        total += cases.Size();
        prepareFailures += harness.Prepare(cases);
    }

    CHECK(prepareFailures == 0);
    CHECK(harness.ReadyCases() == total);

    const char* skipped = nullptr;
    const uint32 failures = harness.Compare(skipped);
    if (skipped != nullptr) {
        printf("[SKIP] BakeMaterialWarp_Compare WARP: %s\n", skipped);
        return;
    }

    CHECK(failures == 0);
}

// 구름 공급: 문맥 값마다 구름 추적 셰이더와 같은 공급 정의로 그린 값과 BakeCloudSupply의 값이 같다.
TEST(BakeMaterialWarp_CloudSupply) {
    SystemAllocator allocator;
    BakeMaterialWarpHarness harness(allocator);
    const Span<const WarpCase> cases = WarpCloudCases();
    CHECK(harness.Prepare(cases) == 0);
    CHECK(harness.ReadyCases() == cases.Size());
    const char* skipped = nullptr;
    const uint32 failures = harness.Compare(skipped);
    if (skipped != nullptr) {
        printf("[SKIP] BakeMaterialWarp_CloudSupply WARP: %s\n", skipped);
        return;
    }

    CHECK(failures == 0);
}

} // namespace bake_material_warp_tests_file
