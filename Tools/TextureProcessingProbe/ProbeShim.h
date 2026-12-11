// UE 5.8 TextureCompressorModule.cpp·TextureLODSettings.cpp 함수 구간을 Rocks 밖에서 컴파일하기
// 위한 대체 정의다(Docs/Design/AssetSystem 12.18 TP-D4). make_golden.py가 UE 클론에서 잘라 온
// 구간(TcmExtract.inc) 앞에 이 헤더를 둔다. UE 헤더는 쓰지 않는다 — 구간이 쓰는 타입·함수만 같은
// 의미로 정의한다(SSE 벡터 연산은 원소별 float 연산과 같은 순서의 스칼라 식).
//
// 초월 함수 판:
// - 기준 판(ROCKS_PROBE_UE_LIBM = 0): Rocks DeterministicMath(같이 컴파일)로 계산하고 float로
//   반올림한다. Rocks 빌드와 정의상 같은 값이다 — 이 판의 출력이 시험 golden이다.
// - UE 판(ROCKS_PROBE_UE_LIBM = 1): UE FMath처럼 호스트 float libm을 부른다. 두 판의 차이가 UE와
//   Rocks의 차이다.
#pragma once

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <utility>
#include <vector>

#if !ROCKS_PROBE_UE_LIBM
#include <DeterministicMath/DeterministicMath.h>
// Rocks 텍스처 보정과 같은 Pow helper(12.18 TP2b — powf 특수값 규칙 + DeterministicMath).
#include "../../Engine/Source/Developer/TextureTools/Private/TextureUeMath.h"
#endif

#ifndef ROCKS_PROBE_UE_LIBM
#error "Define ROCKS_PROBE_UE_LIBM to 0 (reference build) or 1 (UE libm build)."
#endif

using int32 = std::int32_t;
using uint32 = std::uint32_t;
using int64 = std::int64_t;
using uint64 = std::uint64_t;
using uint8 = std::uint8_t;

#define check(expression)                                                                          \
    do {                                                                                           \
        if (!(expression)) {                                                                       \
            std::fprintf(stderr, "probe check failed: %s (%s:%d)\n", #expression, __FILE__,        \
                         __LINE__);                                                                \
            std::_Exit(3);                                                                         \
        }                                                                                          \
    } while (0)
#define checkSlow(expression) check(expression)
#define checkf(expression, ...) check(expression)
#define TEXT(text) text
#define TRACE_CPUPROFILER_EVENT_SCOPE(name)
#define UE_LOGF(...)
#define MoveTemp(value) std::move(value)
#define PLATFORM_CACHE_LINE_SIZE 64
#define IMAGECORE_API

// UE Swap(Templates/UnrealTemplate.h).
template <class T>
void Swap(T& a, T& b) {
    std::swap(a, b);
}

#undef PI
constexpr float PI = 3.1415926535897932f;
constexpr float SMALL_NUMBER = 1.e-8f;
constexpr float KINDA_SMALL_NUMBER = 1.e-4f;
constexpr uint32 MAX_uint32 = 0xffffffffu;

// Rocks build_kernel과 같은 식이다(exp(x) = Exp2(x · log2 e) — 12.18 TP-D3).
constexpr double ProbeLog2E = 1.4426950408889634073599246810019;

// Angular 구간이 부르는 C sinf·cosf다(12.18 TP6). 기준 판은 probe 본문이 TcmExtract.inc 앞에서
// sinf·cosf를 이 함수로 바꾼다.
inline float ProbeSinf(float value) {
#if ROCKS_PROBE_UE_LIBM
    return sinf(value);
#else
    return rocks::texture_build_detail::UeSinFloat(value);
#endif
}

inline float ProbeCosf(float value) {
#if ROCKS_PROBE_UE_LIBM
    return cosf(value);
#else
    return rocks::texture_build_detail::UeCosFloat(value);
#endif
}

// 위도·경도 조회(FImageViewLongLat::LookupLongLatDouble — Renderer 28.10절 RS5h1)가 부르는 C
// atan2·acos(double)다. 기준 판은 probe 본문이 TcmExtract.inc 앞에서 이 함수로 바꾼다.
inline double ProbeAtan2(double y, double x) {
#if ROCKS_PROBE_UE_LIBM
    return atan2(y, x);
#else
    return rocks::deterministic::Atan2(y, x);
#endif
}

inline double ProbeAcos(double value) {
#if ROCKS_PROBE_UE_LIBM
    return acos(value);
#else
    return rocks::deterministic::Acos(value);
#endif
}

struct FVector;

struct FMath {
    template <class T>
    static T Square(T value) {
        return value * value;
    }

    // UE FMath는 섞인 정수 타입(int32·int64)을 받는다 — 공통 타입으로 비교한다. 비교 식은 UE 5.8과
    // 같다(GenericPlatformMath.h 944–970: Min = A < B ? A : B, Max = B < A ? A : B,
    // UnrealMathUtility.h 592: Clamp = Max(Min(X, Max), Min) — 부호 있는 0·NaN도 UE와 같은 값).
    template <class T, class U>
    static auto Min(T a, U b) -> decltype(a + b) {
        using C = decltype(a + b);
        return static_cast<C>(a) < static_cast<C>(b) ? static_cast<C>(a) : static_cast<C>(b);
    }

    template <class T, class U>
    static auto Max(T a, U b) -> decltype(a + b) {
        using C = decltype(a + b);
        return static_cast<C>(b) < static_cast<C>(a) ? static_cast<C>(a) : static_cast<C>(b);
    }

    template <class T, class U, class V>
    static auto Clamp(T value, U minimum, V maximum) -> decltype(value + minimum + maximum) {
        return Max(Min(value, maximum), minimum);
    }

    template <class T>
    static T Min3(T a, T b, T c) {
        return Min(Min(a, b), c);
    }

    template <class T>
    static T Max3(T a, T b, T c) {
        return Max(Max(a, b), c);
    }

    // UE Lerp = A + Alpha · (B − A)(UnrealMathUtility.h 1123).
    static float Lerp(float a, float b, float alpha) {
        return a + alpha * (b - a);
    }

    // UE IsNearlyEqual·IsNearlyZero(<=)다.
    static bool IsNearlyEqual(float a, float b, float tolerance) {
        return fabsf(a - b) <= tolerance;
    }

    static bool IsNearlyZero(float value, float tolerance) {
        return fabsf(value) <= tolerance;
    }

    static float Abs(float value) {
        return fabsf(value);
    }

    // UE RoundToInt(float) = FloorToInt32(F + 0.5f), CeilToInt·TruncToInt32(float).
    static int32 RoundToInt(float value) {
        return static_cast<int32>(floorf(value + 0.5f));
    }

    static int32 CeilToInt(float value) {
        return static_cast<int32>(ceilf(value));
    }

    static int32 TruncToInt32(float value) {
        return static_cast<int32>(value);
    }

    static int32 TruncToInt(float value) {
        return static_cast<int32>(value);
    }

    // UE FloorLog2(uint32) — 0이면 0(GenericPlatformMath.h).
    static uint32 FloorLog2(uint32 value) {
        uint32 log = 0;
        while (value > 1) {
            value >>= 1;
            ++log;
        }

        return log;
    }

    // UnrealMath.cpp 2153–2181(잘라 온 구간이 정의한다 — 12.18 TP6).
    static bool SphereConeIntersection(const FVector& SphereCenter, float SphereRadius,
                                       const FVector& ConeAxis, float ConeAngleSin,
                                       float ConeAngleCos);

    // UE Cos(float) = cosf, Log2(float) = Loge · 1.44269502f(UnrealMathUtility.h 729).
    static float Cos(float value) {
        return ProbeCosf(value);
    }

#if ROCKS_PROBE_UE_LIBM
    static float Log2(float value) {
        return logf(value) * 1.44269502f;
    }
#else
    static float Log2(float value) {
        return rocks::texture_build_detail::UeLog2Float(value);
    }
#endif

    // UE GridSnap(int)(UnrealMathUtility.h 685 — 정수 나눗셈).
    static int32 GridSnap(int32 location, int32 grid) {
        return grid == 0 ? location : ((location + grid / 2) / grid) * grid;
    }

    static int32 GreatestCommonDivisor(int32 a, int32 b) {
        while (b != 0) {
            const int32 t = b;
            b = a % b;
            a = t;
        }

        return a;
    }

    // UE GenericPlatformMath.cpp 88–98.
    static float Fmod(float x, float y) {
        return fabsf(y) <= SMALL_NUMBER ? 0.0f : fmodf(x, y);
    }

    template <class T>
    static bool IsPowerOfTwo(T value) {
        return value > 0 && (value & (value - 1)) == 0;
    }

    template <class T>
    static T DivideAndRoundUp(T dividend, T divisor) {
        return (dividend + divisor - 1) / divisor;
    }

    // sqrt는 IEEE 기본 연산이라 두 판이 같다(UE sqrtf = 정확 반올림).
    static float Sqrt(float value) {
        return sqrtf(value);
    }

#if ROCKS_PROBE_UE_LIBM
    static float Exp(float value) {
        return expf(value);
    }

    static float Pow(float base, float exponent) {
        return powf(base, exponent);
    }
#else
    static float Exp(float value) {
        return static_cast<float>(
            rocks::deterministic::Exp2(static_cast<double>(value) * ProbeLog2E));
    }

    static float Pow(float base, float exponent) {
        return rocks::texture_build_detail::UePow(base, exponent);
    }
#endif
};

// UE FColor다(구간이 쓰는 칸만 — 메모리 배치는 쓰지 않는다).
struct FColor {
    uint8 R = 0;
    uint8 G = 0;
    uint8 B = 0;
    uint8 A = 0;
};

struct FLinearColor {
    float R = 0.0f;
    float G = 0.0f;
    float B = 0.0f;
    float A = 0.0f;

    FLinearColor() = default;

    FLinearColor(float r, float g, float b, float a = 1.0f) : R(r), G(g), B(b), A(a) {
    }

    // UE Color.h 838–843: sRGB 표와 알파 v × (1/255).
    FLinearColor(const FColor& color)
        : R(sRGBToLinearTable[color.R]), G(sRGBToLinearTable[color.G]),
          B(sRGBToLinearTable[color.B]), A(static_cast<float>(color.A) * (1.0f / 255.0f)) {
    }

    static const FLinearColor Transparent;

    // UE Color.h 342: 네 채널 모두 엄격 <.
    bool Equals(const FLinearColor& other, float tolerance) const {
        return fabsf(R - other.R) < tolerance && fabsf(G - other.G) < tolerance &&
               fabsf(B - other.B) < tolerance && fabsf(A - other.A) < tolerance;
    }

    // Color.cpp 383–443(잘라 온 구간이 정의한다).
    FLinearColor LinearRGBToHSV() const;
    FLinearColor HSVToLinearRGB() const;

    FLinearColor operator*(const FLinearColor& other) const {
        return FLinearColor(R * other.R, G * other.G, B * other.B, A * other.A);
    }

    FLinearColor& operator*=(float scalar) {
        R *= scalar;
        G *= scalar;
        B *= scalar;
        A *= scalar;
        return *this;
    }

    // UE Color.h sRGBToLinearTable(잘라 온 구간 그대로)과 Color.cpp Pow22OneOver255Table 선언이다.
#include "ColorTables.inc"
    static float Pow22OneOver255Table[256];

    float& Component(int32 index) {
        return (&R)[index];
    }

    const float& Component(int32 index) const {
        return (&R)[index];
    }

    FLinearColor operator+(const FLinearColor& other) const {
        return FLinearColor(R + other.R, G + other.G, B + other.B, A + other.A);
    }

    FLinearColor& operator+=(const FLinearColor& other) {
        R += other.R;
        G += other.G;
        B += other.B;
        A += other.A;
        return *this;
    }

    FLinearColor operator*(float scalar) const {
        return FLinearColor(R * scalar, G * scalar, B * scalar, A * scalar);
    }

    // UE Color.h 308–315: 역수를 곱한다(나눗셈이 아니다).
    FLinearColor& operator/=(float scalar) {
        const float inverse = 1.0f / scalar;
        R *= inverse;
        G *= inverse;
        B *= inverse;
        A *= inverse;
        return *this;
    }
};

inline const FLinearColor FLinearColor::Transparent(0.0f, 0.0f, 0.0f, 0.0f);

// UE Color.h 530: Scalar · Color.
inline FLinearColor operator*(float scalar, const FLinearColor& color) {
    return FLinearColor(color.R * scalar, color.G * scalar, color.B * scalar, color.A * scalar);
}

// UE FVector(double — NormalizeMip의 GetSafeNormal, Vector.h 2058–2073, Angular의 Normalize·
// 연산자 Vector.h 1522–1775)와 FVector3f::Size(√((x² + y²) + z²)).
struct FVector {
    using FReal = double;

    double X = 0.0;
    double Y = 0.0;
    double Z = 0.0;

    FVector() = default;

    FVector(double x, double y, double z) : X(x), Y(y), Z(z) {
    }

    template <class T>
    FVector operator*(T scale) const {
        return FVector(X * static_cast<double>(scale), Y * static_cast<double>(scale),
                       Z * static_cast<double>(scale));
    }

    FVector operator-(const FVector& other) const {
        return FVector(X - other.X, Y - other.Y, Z - other.Z);
    }

    FVector operator-() const {
        return FVector(-X, -Y, -Z);
    }

    double operator|(const FVector& other) const {
        return X * other.X + Y * other.Y + Z * other.Z;
    }

    FVector operator^(const FVector& other) const {
        return FVector(Y * other.Z - Z * other.Y, Z * other.X - X * other.Z,
                       X * other.Y - Y * other.X);
    }

    double Size() const {
        return std::sqrt(X * X + Y * Y + Z * Z);
    }

    // SSE InvSqrt(double)는 정확한 1/sqrt다(UnrealPlatformMathSSE.h 35–44).
    bool Normalize(double tolerance = 1.e-8f) {
        const double squareSum = X * X + Y * Y + Z * Z;
        if (squareSum > tolerance) {
            const double scale = 1.0 / std::sqrt(squareSum);
            X *= scale;
            Y *= scale;
            Z *= scale;
            return true;
        }

        return false;
    }

    FVector GetSafeNormal(double tolerance, const FVector& resultIfZero) const {
        const double squareSum = X * X + Y * Y + Z * Z;
        if (squareSum == 1.f) {
            return *this;
        } else if (squareSum < tolerance) {
            return resultIfZero;
        }

        const double scale = 1.0 / std::sqrt(squareSum);
        return FVector(X * scale, Y * scale, Z * scale);
    }
};

struct FVector3f {
    float X = 0.0f;
    float Y = 0.0f;
    float Z = 0.0f;

    FVector3f(float x, float y, float z) : X(x), Y(y), Z(z) {
    }

    // UE FVector3f(const FVector&)(성분마다 float 변환 — LookupLongLatFloat).
    explicit FVector3f(const FVector& value)
        : X(static_cast<float>(value.X)), Y(static_cast<float>(value.Y)),
          Z(static_cast<float>(value.Z)) {
    }

    float Size() const {
        return sqrtf(X * X + Y * Y + Z * Z);
    }
};

constexpr float UE_SMALL_NUMBER = SMALL_NUMBER;

// UE ECompositeTextureMode(값 그대로).
enum ECompositeTextureMode {
    CTM_Disabled,
    CTM_NormalRoughnessToRed,
    CTM_NormalRoughnessToGreen,
    CTM_NormalRoughnessToBlue,
    CTM_NormalRoughnessToAlpha,
};

inline int32 ImageParallelForComputeNumJobsForPixels(int64& pixelsPerJob, int64 pixels) {
    pixelsPerJob = pixels;
    return 1;
}

struct FVector4f {
    float X = 0.0f;
    float Y = 0.0f;
    float Z = 0.0f;
    float W = 0.0f;

    FVector4f() = default;

    FVector4f(float x, float y, float z, float w) : X(x), Y(y), Z(z), W(w) {
    }

    float& operator[](int32 index) {
        return (&X)[index];
    }

    const float& operator[](int32 index) const {
        return (&X)[index];
    }

    bool operator!=(const FVector4f& other) const {
        return X != other.X || Y != other.Y || Z != other.Z || W != other.W;
    }

    // UE Vector4.h 820: 허용 오차 이하(<=)면 같다.
    bool Equals(const FVector4f& other, float tolerance = KINDA_SMALL_NUMBER) const {
        return fabsf(X - other.X) <= tolerance && fabsf(Y - other.Y) <= tolerance &&
               fabsf(Z - other.Z) <= tolerance && fabsf(W - other.W) <= tolerance;
    }
};

template <class T>
struct TArray {
    std::vector<T> Items;

    int64 Num() const {
        return static_cast<int64>(Items.size());
    }

    T& operator[](int64 index) {
        return Items[static_cast<size_t>(index)];
    }

    const T& operator[](int64 index) const {
        return Items[static_cast<size_t>(index)];
    }

    T& Last() {
        return Items.back();
    }

    T* GetData() {
        return Items.data();
    }

    const T* GetData() const {
        return Items.data();
    }

    int64 GetSlack() const {
        return static_cast<int64>(Items.capacity() - Items.size());
    }

    void Empty(int64 slack = 0) {
        Items.clear();
        Items.shrink_to_fit();
        Items.reserve(static_cast<size_t>(slack));
    }

    void SetNum(int64 count) {
        Items.resize(static_cast<size_t>(count));
    }

    void AddUninitialized(int64 count) {
        Items.resize(Items.size() + static_cast<size_t>(count));
    }

    template <class... Args>
    T& Emplace_GetRef(Args&&... args) {
        check(Items.size() < Items.capacity());
        Items.emplace_back(std::forward<Args>(args)...);
        return Items.back();
    }
};

template <class T>
using TArray64 = TArray<T>;

namespace ERawImageFormat {
enum Type {
    RGBA32F,
};
} // namespace ERawImageFormat

enum class EGammaSpace {
    Linear,
};

// RGBA32F 그림 하나다(구간이 쓰는 멤버만). SizeX·SizeY·NumSlices만 줄여 다시 쓰는 사용(평균 사슬
// 임시 그림)을 위해 RawData는 처음 크기를 그대로 둔다.
struct FImage {
    int64 SizeX = 0;
    int64 SizeY = 0;
    int64 NumSlices = 1;
    ERawImageFormat::Type Format = ERawImageFormat::RGBA32F;
    EGammaSpace GammaSpace = EGammaSpace::Linear;
    TArray64<uint8> RawData;

    FImage() = default;

    FImage(int64 x, int64 y, int64 slices, ERawImageFormat::Type format,
           EGammaSpace gamma = EGammaSpace::Linear) {
        Init(x, y, slices, format, gamma);
    }

    void Init(int64 x, int64 y, int64 slices, ERawImageFormat::Type format,
              EGammaSpace gamma = EGammaSpace::Linear) {
        SizeX = x;
        SizeY = y;
        NumSlices = slices;
        Format = format;
        GammaSpace = gamma;
        RawData.Items.assign(static_cast<size_t>(x * y * slices) * sizeof(FLinearColor), 0);
    }

    // UE AsRGBA32F(TArrayView64)처럼 []·GetData를, probe 본문처럼 포인터 변환·->를 둘 다 받는다.
    struct ColorSpan {
        FLinearColor* Data;

        FLinearColor& operator[](int64 index) const {
            return Data[index];
        }

        FLinearColor* GetData() const {
            return Data;
        }

        FLinearColor* operator->() const {
            return Data;
        }

        operator FLinearColor*() const {
            return Data;
        }
    };

    ColorSpan AsRGBA32F() const {
        return ColorSpan{reinterpret_cast<FLinearColor*>(const_cast<uint8*>(RawData.Items.data()))};
    }

    int64 GetNumPixels() const {
        return SizeX * SizeY * NumSlices;
    }

    int64 GetSliceNumPixels() const {
        return SizeX * SizeY;
    }

    void Swap(FImage& other) {
        std::swap(*this, other);
    }

    void CopyTo(FImage& dest, ERawImageFormat::Type format, EGammaSpace gamma) const {
        check(format == ERawImageFormat::RGBA32F && gamma == EGammaSpace::Linear);
        dest = *this;
    }
};

// UE TArrayView64다(얕은 const — const 보기에서도 원소를 고칠 수 있다).
template <class T>
struct TArrayView64 {
    T* Data = nullptr;
    int64 Count = 0;

    TArrayView64() = default;

    TArrayView64(T* data, int64 count) : Data(data), Count(count) {
    }

    TArrayView64(TArray<T>& array) : Data(array.GetData()), Count(array.Num()) {
    }

    int64 Num() const {
        return Count;
    }

    T& operator[](int64 index) const {
        return Data[index];
    }

    T* begin() const {
        return Data;
    }

    T* end() const {
        return Data + Count;
    }
};

// UE FImageView다(RawData는 포인터 — FImage에서 만든다).
struct FImageView {
    int64 SizeX = 0;
    int64 SizeY = 0;
    int64 NumSlices = 1;
    ERawImageFormat::Type Format = ERawImageFormat::RGBA32F;
    EGammaSpace GammaSpace = EGammaSpace::Linear;
    void* RawData = nullptr;

    FImageView() = default;

    FImageView(const FImage& image)
        : SizeX(image.SizeX), SizeY(image.SizeY), NumSlices(image.NumSlices), Format(image.Format),
          GammaSpace(image.GammaSpace), RawData(const_cast<uint8*>(image.RawData.Items.data())) {
    }

    int64 GetNumPixels() const {
        return SizeX * SizeY * NumSlices;
    }

    TArrayView64<FLinearColor> AsRGBA32F() const {
        return TArrayView64<FLinearColor>(static_cast<FLinearColor*>(RawData), GetNumPixels());
    }
};

// UE ImageCore.h EResizeImageFilter(값 그대로)와 ENUM_CLASS_FLAGS 연산.
enum class EResizeImageFilter : uint32 {
    Default = 0,
    PointSample,
    Box,
    Triangle,
    CubicGaussian,
    CubicSharp,
    CubicMitchell,
    AdaptiveSharp,
    AdaptiveSmooth,
    MitchellOneQuarter,
    MitchellOneSixth,
    MitchellNegOneSixth,
    MitchellNegOneThird,
    Lanczos4,
    Lanczos5,
    WithoutFlagsMask = 63,
    Flag_WrapX = 64,
    Flag_WrapY = 128,
    Flag_AlphaWeighted = 256,
};

inline EResizeImageFilter operator&(EResizeImageFilter a, EResizeImageFilter b) {
    return static_cast<EResizeImageFilter>(static_cast<uint32>(a) & static_cast<uint32>(b));
}

// UE ETextureDownscaleOptions(값 그대로).
enum class ETextureDownscaleOptions : uint8 {
    Default,
    Unfiltered,
    SimpleAverage,
    Sharpen0,
    Sharpen1,
    Sharpen2,
    Sharpen3,
    Sharpen4,
    Sharpen5,
    Sharpen6,
    Sharpen7,
    Sharpen8,
    Sharpen9,
    Sharpen10,
};

// UE ImageParallelFor.h의 행 처리(직렬 — 행 순서대로, RGBA32F만).
namespace FImageCore {

using ::EResizeImageFilter;

// UE ResizeImageAllocDest(RGBA32F 갈래 — probe 본문이 stb_image_resize2로 정의한다).
void ResizeImageAllocDest(const FImageView& source, FImage& dest, int32 sizeX, int32 sizeY,
                          EResizeImageFilter filter);

enum class ProcessLinearPixelsAction {
    ReadOnly,
    Modified,
};

inline int64 ImageParallelForComputeNumRows(const FImageView& image) {
    return image.SizeY * image.NumSlices;
}

template <class Lambda>
void ImageParallelProcessLinearPixels(const char* name, const FImageView& image,
                                      const Lambda& body) {
    (void)name;
    check(image.Format == ERawImageFormat::RGBA32F);
    FLinearColor* start = static_cast<FLinearColor*>(image.RawData);
    for (int64 y = 0; y < ImageParallelForComputeNumRows(image); ++y) {
        TArrayView64<FLinearColor> row(start + y * image.SizeX, image.SizeX);
        (void)body(row, y);
    }
}

// RGBA32F 밖 형식은 probe가 쓰지 않는다.
inline void CopyImage(const FImageView& from, const FImageView& to) {
    (void)from;
    (void)to;
    check(false);
}

FLinearColor ComputeImageLinearAverage(const FImageView& image);

} // namespace FImageCore

// ---- 병렬 helper(직렬 — 결과는 행 분할과 무관) ----

enum class EParallelForFlags {
    None,
    Unbalanced,
};

inline int32 ImageParallelForComputeNumJobsForRows(int32& rowsPerJob, int64 sizeX, int64 sizeY) {
    (void)sizeX;
    rowsPerJob = static_cast<int32>(sizeY);
    return 1;
}

template <class Body>
void ParallelFor(const char* name, int32 count, int32 minBatch, Body body,
                 EParallelForFlags flags = EParallelForFlags::None) {
    (void)name;
    (void)minBatch;
    (void)flags;
    for (int32 index = 0; index < count; ++index) {
        body(index);
    }
}

struct FPlatformAtomics {
    static int64 InterlockedAdd(int64* value, int64 amount) {
        const int64 old = *value;
        *value += amount;
        return old;
    }
};

namespace LowLevelTasks {
enum class ETaskPriority {
    BackgroundNormal,
};
} // namespace LowLevelTasks

namespace UE::Tasks {

template <class T>
struct TTask {
    void GetResult() {
    }
};

template <class Body>
TTask<void> Launch(const char* name, Body body) {
    (void)name;
    body();
    return {};
}

template <class Body>
TTask<void> Launch(const char* name, Body body, LowLevelTasks::ETaskPriority priority) {
    (void)priority;
    return Launch(name, body);
}

} // namespace UE::Tasks

// ---- SSE 벡터 연산(원소별 float — _mm_add_ps·_mm_mul_ps·_mm_div_ps와 같은 IEEE 결과) ----

struct VectorRegister4Float {
    float V[4];
};

inline uint32 ProbeBits(float value) {
    uint32 bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

inline float ProbeFloat(uint32 bits) {
    float value = 0.0f;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

inline VectorRegister4Float VectorLoad(const float* data) {
    return {{data[0], data[1], data[2], data[3]}};
}

inline void VectorStore(const VectorRegister4Float& value, float* data) {
    for (int i = 0; i < 4; ++i) {
        data[i] = value.V[i];
    }
}

inline VectorRegister4Float VectorSetFloat1(float value) {
    return {{value, value, value, value}};
}

inline VectorRegister4Float VectorZeroFloat() {
    return VectorSetFloat1(0.0f);
}

inline VectorRegister4Float MakeVectorRegisterFloat(float x, float y, float z, float w) {
    return {{x, y, z, w}};
}

inline VectorRegister4Float MakeVectorRegisterFloatMask(uint32 x, uint32 y, uint32 z, uint32 w) {
    return {{ProbeFloat(x), ProbeFloat(y), ProbeFloat(z), ProbeFloat(w)}};
}

inline VectorRegister4Float VectorAdd(const VectorRegister4Float& a,
                                      const VectorRegister4Float& b) {
    return {{a.V[0] + b.V[0], a.V[1] + b.V[1], a.V[2] + b.V[2], a.V[3] + b.V[3]}};
}

inline VectorRegister4Float VectorSubtract(const VectorRegister4Float& a,
                                           const VectorRegister4Float& b) {
    return {{a.V[0] - b.V[0], a.V[1] - b.V[1], a.V[2] - b.V[2], a.V[3] - b.V[3]}};
}

inline VectorRegister4Float VectorMultiply(const VectorRegister4Float& a,
                                           const VectorRegister4Float& b) {
    return {{a.V[0] * b.V[0], a.V[1] * b.V[1], a.V[2] * b.V[2], a.V[3] * b.V[3]}};
}

inline VectorRegister4Float VectorDivide(const VectorRegister4Float& a,
                                         const VectorRegister4Float& b) {
    return {{a.V[0] / b.V[0], a.V[1] / b.V[1], a.V[2] / b.V[2], a.V[3] / b.V[3]}};
}

// SSE minps·maxps(a < b ? a : b, a > b ? a : b — NaN이면 둘째 값).
inline VectorRegister4Float VectorMin(const VectorRegister4Float& a,
                                      const VectorRegister4Float& b) {
    VectorRegister4Float out;
    for (int i = 0; i < 4; ++i) {
        out.V[i] = a.V[i] < b.V[i] ? a.V[i] : b.V[i];
    }

    return out;
}

inline VectorRegister4Float VectorMax(const VectorRegister4Float& a,
                                      const VectorRegister4Float& b) {
    VectorRegister4Float out;
    for (int i = 0; i < 4; ++i) {
        out.V[i] = a.V[i] > b.V[i] ? a.V[i] : b.V[i];
    }

    return out;
}

// UnrealMathSSE.h 1493–1506: (x·x' + y·y') + z·z'를 네 칸에 복제한다.
inline VectorRegister4Float VectorDot3(const VectorRegister4Float& a,
                                       const VectorRegister4Float& b) {
    const VectorRegister4Float product = VectorMultiply(a, b);
    const float sum = (product.V[0] + product.V[1]) + product.V[2];
    return VectorSetFloat1(sum);
}

inline VectorRegister4Float VectorCompareGT(const VectorRegister4Float& a,
                                            const VectorRegister4Float& b) {
    VectorRegister4Float out;
    for (int i = 0; i < 4; ++i) {
        out.V[i] = ProbeFloat(a.V[i] > b.V[i] ? 0xffffffffu : 0u);
    }

    return out;
}

inline VectorRegister4Float VectorSelect(const VectorRegister4Float& mask,
                                         const VectorRegister4Float& a,
                                         const VectorRegister4Float& b) {
    VectorRegister4Float out;
    for (int i = 0; i < 4; ++i) {
        const uint32 m = ProbeBits(mask.V[i]);
        out.V[i] = ProbeFloat((m & ProbeBits(a.V[i])) | (~m & ProbeBits(b.V[i])));
    }

    return out;
}

// ---- 빌드 설정과 텍스처(구간이 읽는 칸만, 값은 UE enum 값) ----

enum TextureMipGenSettings : int {
    TMGS_FromTextureGroup,
    TMGS_SimpleAverage,
    TMGS_Sharpen0,
    TMGS_Sharpen1,
    TMGS_Sharpen2,
    TMGS_Sharpen3,
    TMGS_Sharpen4,
    TMGS_Sharpen5,
    TMGS_Sharpen6,
    TMGS_Sharpen7,
    TMGS_Sharpen8,
    TMGS_Sharpen9,
    TMGS_Sharpen10,
    TMGS_NoMipmaps,
    TMGS_LeaveExistingMips,
    TMGS_Blur1,
    TMGS_Blur2,
    TMGS_Blur3,
    TMGS_Blur4,
    TMGS_Blur5,
    TMGS_Unfiltered,
    TMGS_Angular,
};

enum TextureCompressionSettings : int {
    TC_Default,
    TC_Normalmap,
    TC_Masks,
};

enum TextureAddress : int {
    TA_Wrap,
    TA_Clamp,
    TA_Mirror,
};

enum class ETextureClass {
    TwoD,
    Cube,
    Array,
    CubeArray,
    Volume,
};

// UE TextureCompressorModule.h FColorAdjustmentParameters(칸 순서 그대로).
struct FColorAdjustmentParameters {
    float AdjustBrightness = 1.0f;
    float AdjustBrightnessCurve = 1.0f;
    float AdjustSaturation = 1.0f;
    float AdjustVibrance = 0.0f;
    float AdjustRGBCurve = 1.0f;
    float AdjustHue = 0.0f;
    float AdjustMinAlpha = 0.0f;
    float AdjustMaxAlpha = 1.0f;
};

struct FTextureBuildSettings {
    uint8 MipGenSettings = TMGS_SimpleAverage;
    float MipSharpening = 0.0f;
    uint32 SharpenMipKernelSize = 2;
    bool bDownsampleWithAverage = true;
    bool bSharpenWithoutColorShift = true;
    bool bBorderColorBlack = false;
    bool bPreserveBorder = false;
    bool bCubemap = false;
    bool bVolume = false;
    bool bTextureArray = false;
    bool bUseNewMipFilter = true;
    bool bDoScaleMipsForAlphaCoverage = false;
    FVector4f AlphaCoverageThresholds;
    int32 TextureAddressModeX = TA_Wrap;
    int32 TextureAddressModeY = TA_Wrap;
    FColorAdjustmentParameters ColorAdjustment;
    bool bChromaKeyTexture = false;
    FColor ChromaKeyColor;
    float ChromaKeyThreshold = 1.0f / 255.0f;
    bool bHDRSource = false;
    bool bForceNoAlphaChannel = false;
    bool bForceAlphaChannel = false;
    bool bHasColorSpaceDefinition = false;
    bool bReplicateRed = false;
    bool bComputeBokehAlpha = false;
    float Downscale = 1.0f;
    uint8 DownscaleOptions = 0;
    // 위도·경도 Cube 면 크기 상한(0 = 없음)과 원본 부호화 덮어쓰기(Renderer 28.10절 RS5h1)다.
    uint32 MaxTextureResolution = 0;
    uint8 SourceEncodingOverride = 0;
};

// UE Exchange·FAsyncTask(Angular 면 작업 — probe는 시작할 때 바로 실행한다, 면마다 겹치지 않는
// 출력이라 결과는 같다)·TIndirectArray.
template <class T>
void Exchange(T& a, T& b) {
    std::swap(a, b);
}

#define FORCEINLINE inline
#define RETURN_QUICK_DECLARE_CYCLE_STAT(name, group)                                               \
    return TStatId {                                                                               \
    }

struct TStatId {};
struct FNonAbandonableTask {};

template <class Worker>
struct FAsyncTask {
    Worker Task;

    template <class... Args>
    explicit FAsyncTask(Args&&... args) : Task(std::forward<Args>(args)...) {
    }

    void StartBackgroundTask() {
        Task.DoWork();
    }

    void EnsureCompletion() {
    }
};

template <class T>
struct TIndirectArray {
    std::vector<std::unique_ptr<T>> Items;

    void Add(T* item) {
        Items.emplace_back(item);
    }

    int32 Num() const {
        return static_cast<int32>(Items.size());
    }

    T& operator[](int32 index) {
        return *Items[static_cast<size_t>(index)];
    }
};

struct ITextureCompressorModule {
    static void GenerateMipChain(const FTextureBuildSettings& Settings, const FImage& BaseImage,
                                 TArray<FImage>& OutMipChain, uint32 MipChainDepth = MAX_uint32);
    static void GenerateAngularFilteredMips(TArray<FImage>& InOutMipChain, int32 NumMips,
                                            uint32 DiffuseConvolveMipLevel);
    static bool DetermineAlphaChannelTransparency(const FTextureBuildSettings& InBuildSettings,
                                                  const FLinearColor& InChannelMin,
                                                  const FLinearColor& InChannelMax,
                                                  bool& bOutAlphaIsTransparent);
    static void
    GenerateBaseCubeMipFromLongitudeLatitude2D(FImage* OutMip, const FImage& SrcImage,
                                               const FTextureBuildSettings& InBuildSettings);
};

// UE TNumericLimits(쓰는 특수화만)다.
template <class T>
struct TNumericLimits;

template <>
struct TNumericLimits<uint32> {
    static constexpr uint32 Max() {
        return MAX_uint32;
    }
};

// UE TextureBuildUtilities.cpp ComputeLongLatCubemapExtents는 TcmExtract.inc 맨 앞에 전역 함수로
// 잘라 온다(UE namespace 밖) — TCM 구간이 부르는 이름으로 잇는다.
uint32 ComputeLongLatCubemapExtents(int32 SrcImageSizeX, uint32 MaxCubemapTextureResolution);

namespace UE::TextureBuildUtilities {
using ::ComputeLongLatCubemapExtents;
} // namespace UE::TextureBuildUtilities

// UE LinearizeToWorkingColorSpace(TCM 1725)는 golden 원본(RGBA32F 선형, 색 공간 정의·부호화
// 덮어쓰기 없음)에서 FImageCore::CopyImage 복사다 — 그 갈래만 둔다.
inline void LinearizeToWorkingColorSpace(const FImage& SrcImage, FImage& DstImage,
                                         const FTextureBuildSettings& BuildSettings) {
    check(SrcImage.Format == ERawImageFormat::RGBA32F &&
          SrcImage.GammaSpace == EGammaSpace::Linear && !BuildSettings.bHasColorSpaceDefinition &&
          BuildSettings.SourceEncodingOverride == 0);
    DstImage = SrcImage;
}

struct FTextureLODGroup {
    TextureMipGenSettings MipGenSettings = TMGS_SimpleAverage;
};

struct UTexture {
    TextureMipGenSettings MipGenSettings = TMGS_SimpleAverage;
    TextureCompressionSettings CompressionSettings = TC_Default;
    int32 LODGroup = 0;
    ETextureClass Class = ETextureClass::TwoD;

    bool IsNormalMap() const {
        return CompressionSettings == TC_Normalmap;
    }

    ETextureClass GetTextureClass() const {
        return Class;
    }
};

struct UTextureLODSettings {
    std::vector<FTextureLODGroup> TextureLODGroups = std::vector<FTextureLODGroup>(1);

    void GetMipGenSettings(const UTexture& Texture, TextureMipGenSettings& OutMipGenSettings,
                           float& OutSharpen, uint32& OutKernelSize,
                           bool& bOutDownsampleWithAverage, bool& bOutSharpenWithoutColorShift,
                           bool& bOutBorderColorBlack) const;
};
