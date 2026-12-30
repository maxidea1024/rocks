#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

// 상수 식 프로그램 명령의 연산이다(Docs/Design/MaterialSystem 9.4절·6.10절, 12.8절 MS3d2). 컴파일러
// 상수 빌더가 프로그램에 넣는 IR 연산 집합(IsMaterialConstantProgramOp)과 Constant·Parameter·
// Texture다. 실행 시 상수 블록 평가가 읽는다(컴파일러 IR 연산 번호와 독립 — 쿠킹이 옮긴다).
//
// UE EPreshaderOpcode(RE/Public/Shader/Preshader.h:19–75) 대응: Constant = ConstantZero·Constant,
// Parameter = Parameter, TextureSize = TextureSize·TexelSize, 사칙·Min·Max·Clamp·Abs·Floor·Ceil·
// Round·Trunc·Frac·Saturate·Sign·Sqrt·Rcp·Length·Normalize·Dot·Cross·Sin·Cos·Tan·Asin·Acos·Atan·
// Atan2·Exp·Exp2·Log·Log2·Log10·Fmod·Modulo·Neg,
// Splat·ComponentSwizzle(Swizzle)·AppendVector(Append), 형 바꿈(Convert). Texture는 TextureSize의
// 피연산자 slot 값이다(UE는 텍스처 index 즉시값). SubsurfaceProfile은 UE 머티리얼 파라미터
// `__SubsurfaceProfile<Guid>`(profile 행 / 255 — Renderer 32.6.5절)를 Rocks가 연산으로 둔 것이다.
// ToonProfile(ToonShading 4.2절)과 SpecularProfile(LayeredSurface 12.3절)도 같다.
// UE에만 있는 것: Fractional·비교·Assign·PushValue(UE도 접지 않거나 평가 내부용 — 9.4절),
// ExternalTextureCoordinateScaleRotation·Offset(MPQ-ExternalTexture), RuntimeVirtualTextureUniform
// (MPQ-VirtualTexture), SparseVolumeTextureUniform(Rocks는 packed 값을 slot 상수
// 블록에 둔다 — 6.14절 7항).
namespace rocks::material {

ROCKS_ENUM()
enum class MaterialConstantOp : uint8 {
    Constant = 0,
    Parameter = 1,
    Texture = 2,
    TextureSize = 3,
    Add = 4,
    Subtract = 5,
    Multiply = 6,
    Divide = 7,
    Min = 8,
    Max = 9,
    Abs = 10,
    Floor = 11,
    Ceil = 12,
    Round = 13,
    Truncate = 14,
    Frac = 15,
    Saturate = 16,
    Sign = 17,
    Sqrt = 18,
    Reciprocal = 19,
    Length = 20,
    Normalize = 21,
    Dot = 22,
    Cross = 23,
    Sin = 24,
    Cos = 25,
    Tan = 26,
    ASin = 27,
    ACos = 28,
    ATan = 29,
    ATan2 = 30,
    Exponential = 31,
    Exponential2 = 32,
    Logarithm = 33,
    Logarithm2 = 34,
    Logarithm10 = 35,
    Fmod = 36,
    Modulo = 37,
    Negate = 38,
    Clamp = 39,
    Splat = 40,
    Swizzle = 41,
    Append = 42,
    Convert = 43,
    // subsurface profile 행 / 255다(UE GetSubsurfaceProfileId — Renderer 32.6.5절). 잎, Float
    // 성분 1.
    SubsurfaceProfile = 44,
    // toon profile 행 / 255다(ToonShading 4.2절). 잎, Float 성분 1.
    ToonProfile = 45,
    // specular profile 행 / 255다(LayeredSurface 12.3절). 잎, Float 성분 1.
    SpecularProfile = 46
};

// 마지막 연산이다(해석의 범위 검사).
inline constexpr MaterialConstantOp LastMaterialConstantOp = MaterialConstantOp::SpecularProfile;

// 연산의 피연산자 수다(Constant·Parameter·Texture와 profile 셋 0, Clamp 3,
// 이항 연산·Dot·Cross·Append 2, 그 밖 1 — 로드 검증 ValidateMaterialArtifact와 실행 평가기가 함께
// 쓴다, 9.4절 MS4a).
constexpr uint8 MaterialConstantOperandCount(MaterialConstantOp op) noexcept {
    switch (op) {
    case MaterialConstantOp::Constant:
    case MaterialConstantOp::Parameter:
    case MaterialConstantOp::Texture:
    case MaterialConstantOp::SubsurfaceProfile:
    case MaterialConstantOp::ToonProfile:
    case MaterialConstantOp::SpecularProfile:
        return 0;
    case MaterialConstantOp::Clamp:
        return 3;
    case MaterialConstantOp::Add:
    case MaterialConstantOp::Subtract:
    case MaterialConstantOp::Multiply:
    case MaterialConstantOp::Divide:
    case MaterialConstantOp::Min:
    case MaterialConstantOp::Max:
    case MaterialConstantOp::Dot:
    case MaterialConstantOp::Cross:
    case MaterialConstantOp::ATan2:
    case MaterialConstantOp::Fmod:
    case MaterialConstantOp::Modulo:
    case MaterialConstantOp::Append:
        return 2;
    default:
        return 1;
    }
}

} // namespace rocks::material
