#pragma once

#include "BakeMaterialWarpCases.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>

// 머티리얼 해석기 WARP 대조 하네스다(Docs/Design/Ignis 14.9.2절 IG4a2c, 14.9.7절 "WARP 대조").
//
// 순서: Prepare가 경우마다 입력 표를 채우고 IR 모듈·생성 원문(공급 stub 포함)을 만들고 CPU 해석기로
// 모드마다(버퍼, 보간 모드 경우는 보간도) 평가한다 — 늘 돈다. Compare가 D3D12 WARP 장치를 만들고
// 모든 경우를 한 번에 컴파일한 뒤 경우마다 그려 읽고 대조한다. 장치·워커·도구 저장소가 없으면 WARP
// 부분만 SKIP이다(skipped에 이유). 장치는 시험용으로 고정한 WARP이고, 올리지 못하면 실패다.
//
// 사용 예:
//   BakeMaterialWarpHarness harness(allocator);
//   CHECK(harness.Prepare(WarpUnaryCases()) == 0);
//   const char* skipped = nullptr;
//   CHECK(harness.Compare(skipped) == 0);
//   if (skipped != nullptr) { printf("[SKIP] ... %s\n", skipped); }
//
// 실패는 경우마다 줄을 찍는다(경우 이름·모드·픽셀·성분·입력·CPU·GPU 값 bit). 컴파일 실패면 생성
// 원문을 out/IgnisWarpFailures/<경우 이름>.rsh에 쓴다.
namespace rocks::bake_material_warp {

// 그리기 모드 수다(0 = 버퍼 — 픽셀 TexCoord가 버퍼 칸, 1 = 보간 — 보간된 CustomizedUv).
inline constexpr uint32 WarpModes = 2;
inline constexpr uint32 WarpBufferMode = 0;
inline constexpr uint32 WarpInterpolatedMode = 1;
// Preview 성분 수다.
inline constexpr uint32 WarpPreviewComponents = 4;

class BakeMaterialWarpHarness {
public:
    explicit BakeMaterialWarpHarness(Allocator& allocator) noexcept;
    ~BakeMaterialWarpHarness() noexcept;

    BakeMaterialWarpHarness(const BakeMaterialWarpHarness&) = delete;
    BakeMaterialWarpHarness& operator=(const BakeMaterialWarpHarness&) = delete;

    // cases를 조립하고 CPU로 평가해 더한다. 실패한 경우 수를 돌려준다(그 경우는 Compare에서 뺀다).
    uint32 Prepare(Span<const WarpCase> cases) noexcept;

    // WARP로 그려 대조한다. 실패한 (경우, 모드) 수를 돌려준다. WARP 부분을 할 수 없으면 skipped에
    // 이유를 두고 0이다.
    uint32 Compare(const char*& skipped) noexcept;

    // 조립에 성공한 경우 수다.
    usize ReadyCases() const noexcept;

private:
    struct Entry;

    // 기본 채우기와 경우의 덧채우기다.
    static void FillInputs(const WarpCase& item, WarpInputs& inputs) noexcept;
    // 모드 mode의 CPU 값을 entry.cpu[mode]에 둔다.
    bool EvaluateCpu(Entry& entry, uint32 mode) noexcept;
    // 구름 경우의 CPU 값을 버퍼 모드 칸에 둔다.
    bool EvaluateCloudCpu(Entry& entry) noexcept;

    Allocator& allocator_;
    Array<UniquePtr<Entry>> entries_;
    // 공급 stub이다(TexCoord 현재 프레임 판 제외 — pass가 정의한다).
    String stubs_;
    bool stubsReady_ = false;
};

} // namespace rocks::bake_material_warp
