#pragma once

#include "BakeMaterialWarpClassDifference.h"
#include "BakeMaterialWarpCoverage.h"
#include "BakeMaterialWarpInputs.h"
#include "BakeMaterialWarpTexture.h"
#include "BakeMaterialWarpTolerance.h"

#include <Platform/PlatformMath.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <MaterialCompiler/MaterialIrTextureSample.h>
#include <MaterialCompiler/MaterialIrValue.h>

// WARP 대조 경우 서술이다(Docs/Design/Ignis 14.9.2절 IG4a2c "파일"·"시험 목록"). 경우 하나가
// 머티리얼 하나다: build가 Preview 결과(Float4)를 IR로 만들고(담기 포함 —
// BakeMaterialWarpCaseBuilder), 하네스가 같은 모듈을 생성 원문으로 WARP에 그려 CPU 해석기 값과
// 성분마다 대조한다.
//
// 입력 채우기: 하네스가 먼저 기본 채우기를 한다 — 피연산자 a의 성분마다 [low[a], high[a]]의 결정적
// 의사 난수(integral이면 정수로 반올림), 앞 픽셀에 specials 줄(arity개씩 — 줄 r이 픽셀 r의 피연산자
// 0..arity−1 모든 성분), 정점 색·world 위치 기본값. 그 뒤 fill이 있으면 덧채운다(미분의 선형 식,
// 행렬, Double 위치).
//
// 사용 예(이항 Float 경우):
//   {.name = "Add.float3", .op = IrOp::Add, .build = BuildWarpBinary, .components = 3}
namespace rocks::bake_material_warp {

class WarpCaseBuilder;
struct WarpCase;

// 경우의 Preview 값(Float4)을 만든다. 실패는 builder가 기록한다(NoIrValue를 돌려도 된다).
using WarpBuildFunction = material::IrValueId (*)(WarpCaseBuilder& builder,
                                                  const WarpCase& item) noexcept;
// 기본 채우기 뒤 입력을 덧채운다.
using WarpFillFunction = void (*)(const WarpCase& item, WarpInputs& inputs) noexcept;

// 기본 범위 끝이다.
inline constexpr float WarpDefaultLow = -4.0f;
inline constexpr float WarpDefaultHigh = 4.0f;
// 특수값 줄의 무한대·NaN이다.
inline constexpr float WarpInfinity = platform::PlatformMath::Infinity<float>();
inline constexpr float WarpNaN = platform::PlatformMath::QuietNaN<float>();
// sin·cos 대조 범위 끝이다(D3D11.3 정밀도 규칙 범위 [−100π, 100π]).
inline constexpr float WarpSinCosLimit = 314.159f;

// 경우 표의 피연산자 넷 모두 같은 범위 [minimum, maximum]이다(지정 초기화 .low·.high).
#define IGNIS_WARP_FLOAT_RANGE(minimum, maximum)                                                   \
    .low = {minimum, minimum, minimum, minimum}, .high = {maximum, maximum, maximum, maximum}

struct WarpCase {
    // 경우 이름이다(실패 줄·실패 원문 파일 이름 — 파일 이름에 쓸 수 있는 글자만).
    StringView name;
    // 덮는 (연산, 스칼라 종류)다.
    material::IrOp op = material::IrOp::Constant;
    material::IrScalar scalar = material::IrScalar::Float;
    WarpBuildFunction build = nullptr;
    // 피연산자 a의 값 범위다.
    float low[WarpOperands] = {WarpDefaultLow, WarpDefaultLow, WarpDefaultLow, WarpDefaultLow};
    float high[WarpOperands] = {WarpDefaultHigh, WarpDefaultHigh, WarpDefaultHigh, WarpDefaultHigh};
    // 참이면 값을 가장 가까운 정수로 둔다(Int·UInt 피연산자는 Float에서 Convert로 만든다 — 정확).
    bool integral = false;
    // 특수값 줄이다(arity개씩).
    Span<const float> specials = {};
    // 피연산자 수(특수값 줄 폭)와 피연산자 성분 수다.
    uint8 arity = 1;
    uint8 components = 1;
    WarpTolerance tolerance = WarpExact;
    // 참이면 보간 모드(IGNIS_EVAL_TEXCOORD_SOURCE 1 — 픽셀 TexCoord가 보간된 CustomizedUv) 판도
    // 그린다.
    bool interpolated = false;
    WarpFillFunction fill = nullptr;
    // 경우 함수가 쓰는 값이다(행 번호, Library 즉시값, 변환 대상 종류 등).
    uint64 parameter = 0;
    uint64 parameter2 = 0;
    // 상수 프로그램의 subsurface profile 행이다(CPU·GPU가 같은 상수 블록을 읽는다).
    uint32 profileRow = 0;
    // 텍스처 경우의 텍스처와 표본 방식이다. 모듈의 모든 텍스처 slot이 이 텍스처를 읽는다.
    const WarpTexture* texture = nullptr;
    material::IrTextureSampleDesc sample = {};
    // 참이면 bias를 mip으로 읽는 셰이더로 컴파일한다(MATERIAL_FORCE_TEXTURE_MIP).
    bool forcesTextureMip = false;
    // 참이면 구름 용도다: 픽셀 칸이 볼륨 표본점이고(BakeMaterialWarpInputs.h), CPU는
    // BakeCloudSupply, GPU는 IgnisCloudEvalPass.rsf다.
    bool cloud = false;
};

// 묶음마다의 경우 표다(BakeMaterialWarp<묶음>Cases.cpp).
Span<const WarpCase> WarpStructureCases() noexcept;
Span<const WarpCase> WarpUnaryCases() noexcept;
Span<const WarpCase> WarpBinaryCases() noexcept;
Span<const WarpCase> WarpTernaryCases() noexcept;
Span<const WarpCase> WarpMatrixCases() noexcept;
Span<const WarpCase> WarpDoubleCases() noexcept;
Span<const WarpCase> WarpLibraryCases() noexcept;
Span<const WarpCase> WarpConstantCases() noexcept;
Span<const WarpCase> WarpTextureCases() noexcept;
// 구름 용도의 공급 경우다. 연산을 덮는 경우가 아니므로 덮기 표에 넣지 않는다.
Span<const WarpCase> WarpCloudCases() noexcept;

// 덮어야 할 (연산, 스칼라 종류) 쌍 표다(BakeMaterialWarpCoverage.cpp — 14.9.2절 IG4a2c "덮기").
Span<const WarpCoverage> WarpRequiredCoverage() noexcept;
// 기록만 하는 특수값 분류 차이 목록이다(BakeMaterialWarpCoverage.cpp — 14.9.7절 "허용 오차").
Span<const WarpClassDifference> WarpKnownClassDifferences() noexcept;

// 공용 경우 함수다(BakeMaterialWarpCaseBuilder.cpp): op를 경우의 스칼라 종류 피연산자에 적용해
// 담는다.
material::IrValueId BuildWarpUnary(WarpCaseBuilder& builder, const WarpCase& item) noexcept;
material::IrValueId BuildWarpBinary(WarpCaseBuilder& builder, const WarpCase& item) noexcept;
material::IrValueId BuildWarpTernary(WarpCaseBuilder& builder, const WarpCase& item) noexcept;

// 행렬 문맥 값을 대조용 값(단위 행렬이 아닌 이진 소수 — 곱이 정확하게 남는다)으로 채운다
// (BakeMaterialWarpMatrixCases.cpp). 행렬 IR 값은 문맥 값으로만 만들 수 있다(상수·조립 연산 없음).
void FillWarpMatrices(const WarpCase& item, WarpInputs& inputs) noexcept;

} // namespace rocks::bake_material_warp
