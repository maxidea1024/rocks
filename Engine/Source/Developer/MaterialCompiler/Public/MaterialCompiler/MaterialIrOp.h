#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

// 머티리얼 IR 연산이다(Docs/Design/MaterialSystem 6.2·6.8·6.9절). 산술·초월 연산은 UE Operator
// 노드의 연산 전부(UE EMaterialExpressionOperatorKind —
// RE/Public/Materials/MaterialExpressionOperator.h:14–100)와 같은 뜻이고, 그 밖에 구조
// 연산(상수·복제·성분 선택·이어 붙이기·변환·선택·분기)·미분·문맥 값을 둔다. 값 번호·hash에
// 들어가므로 순서를 바꾸지 않고 끝에만 더한다.
namespace rocks::material {

enum class IrOp : uint8 {
    // 구조 연산.
    Constant = 0,
    // 스칼라를 성분 수만큼 복제한다(즉시값 없음 — 결과 타입이 성분 수를 준다).
    Splat = 1,
    // 성분 선택이다. 즉시값 [0]에 성분 번호를 2 bit씩(성분 0이 하위) 담는다.
    Swizzle = 2,
    Append = 3,
    // 스칼라 종류 변환이다(결과 타입이 대상 종류).
    Convert = 4,
    // 조건 선택이다(두 값을 모두 계산한다).
    Select = 5,
    // 동적 분기다(UE IfThenElse — 원문은 [branch] if).
    Branch = 6,

    // 단항(UE Operator 단항).
    BitwiseNot = 7,
    Negate = 8,
    Not = 9,
    Abs = 10,
    ACos = 11,
    ACosFast = 12,
    ACosh = 13,
    ASin = 14,
    ASinFast = 15,
    ASinh = 16,
    ATan = 17,
    ATanFast = 18,
    ATanh = 19,
    Ceil = 20,
    Cos = 21,
    Cosh = 22,
    Exponential = 23,
    Exponential2 = 24,
    Floor = 25,
    Frac = 26,
    IsFinite = 27,
    IsInf = 28,
    IsNan = 29,
    Length = 30,
    Logarithm = 31,
    Logarithm10 = 32,
    Logarithm2 = 33,
    WorldPositionTile = 34,
    Reciprocal = 35,
    Round = 36,
    Rsqrt = 37,
    Saturate = 38,
    Sign = 39,
    Sin = 40,
    Sinh = 41,
    Sqrt = 42,
    Tan = 43,
    Tanh = 44,
    Transpose = 45,
    Truncate = 46,
    Normalize = 47,
    Ddx = 48,
    Ddy = 49,

    // 이항(UE Operator 이항).
    Equals = 50,
    GreaterThan = 51,
    GreaterThanOrEquals = 52,
    LessThan = 53,
    LessThanOrEquals = 54,
    NotEquals = 55,
    And = 56,
    Or = 57,
    Add = 58,
    Subtract = 59,
    Multiply = 60,
    MatrixMultiply = 61,
    Divide = 62,
    Modulo = 63,
    BitwiseAnd = 64,
    BitwiseOr = 65,
    BitwiseXor = 66,
    BitShiftLeft = 67,
    BitShiftRight = 68,
    ATan2 = 69,
    ATan2Fast = 70,
    Cross = 71,
    Distance = 72,
    Dot = 73,
    Fmod = 74,
    Max = 75,
    Min = 76,
    Pow = 77,
    Step = 78,

    // 삼항(UE Operator 삼항).
    Clamp = 79,
    Lerp = 80,
    Smoothstep = 81,

    // 문맥 값이다(6.9절). 즉시값 [0]은 문맥 값 표 번호, [1]은 IrExternVariant이고, 피연산자는
    // 함수형 값의 인자(0–3개)다.
    Extern = 82,

    // 정점 → 픽셀 보간 값이다(6.9절 MS2b4a — VertexInterpolator). 피연산자는 정점 문맥 값, 즉시값
    // [0]은 모듈이 정한 첫 성분 번호(성분 단위 오프셋)다.
    Interpolate = 83,

    // 늦은 진단의 자리 값이다(6.10절 MS2c1 — TODO 노드·모르는 노드). 즉시값 [0]은 종류
    // (IrPendingKind), [1]은 선행 ID 번호, [2]·[3]은 노드 NodeId(high·low)다.
    Pending = 84,

    // 수 파라미터 읽기다(6.10절 MS2c2). 즉시값 [0]·[1]은 ParameterId(high·low), [2]는
    // IrParameterKind, [3]은 파라미터 표 번호(빌더 표 → 모듈이 ParameterId 순으로 다시 매긴다).
    Parameter = 85,
    // 파라미터 컬렉션 벡터 하나다(6.10절 MS2c2). 즉시값 [0]·[1]은 컬렉션 asset id, [2]는 벡터 번호,
    // [3]은 그 컬렉션의 벡터 수다.
    CollectionValue = 86,

    // 텍스처 하나다(6.10절 MS2c3). 즉시값 [0]·[1]은 asset id 또는 ParameterId, [2]는 출처
    // (IrTextureSource) | 샘플 종류 << 8, [3]은 텍스처 표 번호(모듈이 (출처, id) 순으로 다시
    // 매긴다).
    Texture = 87,
    // 텍스처 샘플이다(6.10절 MS2c3). 피연산자 [텍스처, uv, mip 값 또는 ddx, ddy]. 즉시값 [0]은 샘플
    // 종류, [1]은 IrTextureMipMode, [2]는 IrSamplerSource, [3]은 gather 채널 | decal << 4. 결과
    // Float4.
    TextureSample = 88,
    // Double uv를 주소 모드대로 Float로 낮춘다(6.10절 MS2c3 — UE WSApplyAddressMode). 즉시값 [0]은
    // 성분마다 2 bit 주소 모드(0 Clamp, 1 Wrap, 2 Mirror).
    AddressDemote = 89,
    // 텍스처 slot의 논리 크기다(6.10절 MS2c3b — UE TextureProperty). 피연산자 텍스처, 즉시값 [0]은
    // 0 크기·1 texel 크기. 빈도 Uniform(상수 식 프로그램 명령).
    TextureSize = 90,
    // 표면 값이다(6.11절 MS2d1). 즉시값 [0]은 번역기 표면 기록 번호다. 모듈에는 남지 않는다(출력
    // 노드가 접어 내보낸다).
    SurfaceRef = 91,
    // 속성 집합 값이다(6.12절 MS2e1). 즉시값 [0]은 번역기 속성 기록 번호다. 모듈에는 남지 않는다
    // (쓰는 곳이 칸을 읽는다).
    AttributesRef = 92,
    // 라이브러리 함수 호출이다(6.13절 MS2f3). 즉시값 [0]은 IrLibraryFunction, [1]–[3]은 그 함수의
    // 정적 인자 묶음(MaterialIrLibrary.h), 피연산자는 실행 값이다. 접지 않는다.
    Library = 93,
    // Custom HLSL 인자 사슬 한 칸이다(6.13절 MS2f5). 즉시값 [0]은 이 칸의 인자 수(1–3), [1]은 앞
    // 칸이 있으면 1이다. 피연산자는 앞 칸(있으면)과 인자 값이다. 원문 값이 아니다(CustomCall이
    // 펼친다).
    CustomArguments = 94,
    // Custom HLSL 함수 호출이다. 즉시값 [0]은 모듈 Custom 함수 표 번호, 피연산자 [0]은 인자 사슬
    // 끝(인자가 없으면 피연산자 없음)이다. 결과 형은 반환 형이고 빈도는 문맥(정점·픽셀)이다. 접지
    // 않는다.
    CustomCall = 95,
    // Custom HLSL 추가 출력이다. 피연산자 [0]은 CustomCall, 즉시값 [0]은 추가 출력 번호다.
    CustomOutput = 96,
    // 사용자 aggregate 값이다(6.12절 개정 88). 즉시값 [0]은 번역기 aggregate 기록 번호다. 모듈에는
    // 남지 않는다(쓰는 곳이 칸을 읽는다).
    AggregateRef = 97,
    // subsurface profile 행 / 255다(Renderer 32.6.5절 — UE `__SubsurfaceProfile<Guid>` 파라미터).
    // 즉시값 [0]·[1]은 profile asset id(null이면 머티리얼 기본 profile — 쿠킹이 번역 순서 첫
    // profile 또는 기본 행으로 바꾼다)다. Float 스칼라, 빈도 Uniform, 상수 식 잎(쿠킹이 머티리얼
    // profile 번호로 바꾼다). 접지 않는다.
    SubsurfaceProfile = 98,
    // sparse volume texture 표본의 네 조각이다(6.14절 4항). 접지 않는다.
    // 미분에서 얻는 mip 수준이다. 피연산자 [SVT, ddx Float3, ddy Float3, Float4(mip bias,
    // SvPosition.x, SvPosition.y, float(StateFrameIndexMod8))], 결과 Float1.
    SparseVolumeMipLevel = 99,
    // page table 조회다. 피연산자 [SVT, uvw Float3, 정수 mip Float1], 결과 tile uvw Float3. 즉시값
    // [0]은 축마다 2 bit 주소 모드(IrAddressMode*), [1]은 두 번째(위) mip 표본이면 1이다.
    SparseVolumePageTable = 100,
    // tile 표본이다. 피연산자 [SVT, tile uvw Float3], 결과 Float4. 즉시값 [0]은 속성(A 0, B 1),
    // [1]은 두 번째 mip 표본이면 1이다.
    SparseVolumeTileData = 101,
    // 두 mip 표본의 보간이다. 피연산자 [아래 Float4, 위 Float4, 비율 Float1], 결과 Float4.
    SparseVolumeCombine = 102,
    // toon profile 행 / 255다(ToonShading 4.2절). 즉시값 [0]·[1]은 profile asset id(null이면 기본
    // 행) 다. 형·빈도·접기 규칙은 SubsurfaceProfile과 같다.
    ToonProfile = 103,
    // specular profile 행 / 255다(LayeredSurface 12.3절). 규칙은 ToonProfile과 같다.
    SpecularProfile = 104,
    // 런타임 가상 텍스처 읽기의 네 조각이다(Docs/Design/VirtualTexture 7.6절). 접지 않는다.
    // 세계 → UV다. 피연산자 [가상 텍스처, 위치 Double3 또는 방향 Float3], 결과 Float2. 즉시값
    // [0]은 방향이면 1이다(원점을 빼지 않는다). adaptive인 가상 텍스처의 위치는 Float4(높은 쪽 둘,
    // 낮은 쪽 둘)이고 둘의 합이 UV다(11.4절).
    VirtualTextureUv = 105,
    // 페이지 테이블 읽기다. 피연산자 [가상 텍스처, uv Float2(adaptive면 VirtualTextureUv의
    // Float4), (ddx, ddy) Float4, mip 값 Float1], 결과 Float4x4(줄: 두 level의 uv, 첫 level의 미분,
    // 둘째 level의 미분, (있으면 1, 섞는 비율, 0, 0)). 즉시값 [0]은 주소
    // 방식(IrVirtualTextureClamp·Wrap), [1]은 mip 값이 level이면 1(아니면 미분에 더하는 bias),
    // [2]는 피드백을 적으면 1이다.
    VirtualTextureLoad = 106,
    // layer 표본이다. 피연산자 [가상 텍스처, VirtualTextureLoad], 결과 Float4. 즉시값 [0]은 layer
    // 번호다.
    VirtualTextureSample = 107,
    // layer의 값에서 속성을 푼다. 피연산자 [가상 텍스처, VirtualTextureLoad, layer 값 Float4, layer
    // 값 Float4(없으면 0)], 결과는 속성의 타입. 즉시값 [0]은 IrVirtualTextureProperty, [1]은
    // VirtualTextureContent다.
    VirtualTextureUnpack = 108,
    // 원본 텍스처 기준의 mip을 장치 텍스처의 mip으로 바꾼다(TextureStreaming 5.8.1절). 스트리밍은
    // 텍스처를 큰 mip 없이 올리므로 장치의 mip 0이 원본의 mip 0이 아닐 수 있다. 피연산자 [텍스처,
    // 논리 크기(TextureSize), mip Float1], 결과 Float1. 즉시값 [0]은 IrResidentMip이다. 접지
    // 않는다.
    ResidentTextureMip = 109
};

// 연산 수다(마지막 값 + 1).
inline constexpr uint32 IrOpCount = 110;

// sparse volume texture 속성 수(A·B)다.
inline constexpr uint32 IrSparseVolumeAttributes = 2;

// Pending 자리 값의 종류다.
enum class IrPendingKind : uint8 {
    // 카탈로그에 없는 노드(V12).
    UnknownNode = 0,
    // 선행이 없는 TODO 노드(PrerequisiteMissing).
    PrerequisiteMissing = 1
};

// 연산이 받는 피연산자 수다(Constant 0, 단항 1, 이항 2, 삼항·선택·분기 3, Append 2). 인자 수가
// 값마다 다른 Extern은 0이다(값의 operandCount를 본다).
ROCKS_MATERIALCOMPILER_API uint8 IrOpArity(IrOp op) noexcept;

// 진단·dump용 영어 이름이다. 범위 밖이면 "Invalid"다.
ROCKS_MATERIALCOMPILER_API StringView IrOpName(IrOp op) noexcept;

} // namespace rocks::material
