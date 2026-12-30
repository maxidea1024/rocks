#pragma once

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>

// affine 산술이다: 값을 "가운데 + 두 변수의 1차식 ± 나머지"로 두고 셈해, 식이 가질 수 있는 값의
// 범위를 구한다. 같은 변수가 여러 번 나와도 구간 산술처럼 범위가 부풀지
// 않는다(Docs/Design/Polyte 9.8.3절, UE TAffine — Rump and Kashiwagi 2015, "Implementation and
// improvements of affine arithmetic").
namespace rocks::polyte_build {

inline constexpr uint32 AffineVariables = 2;

inline float AffineAbs(float value) noexcept {
    return math::Abs(value);
}

inline Vec3 AffineAbs(const Vec3& value) noexcept {
    return value.GetAbs();
}

// 두 변수는 −1부터 1까지다. rest는 음수가 아니고 성분마다 독립이다.
template <class T>
struct Affine {
    T center{};
    T rest{};
    T terms[AffineVariables] = {};

    static Affine Constant(const T& value) noexcept {
        Affine result;
        result.center = value;
        return result;
    }

    // 어디인지 모르는 범위다.
    static Affine Range(const T& minimum, const T& maximum) noexcept {
        Affine result;
        result.center = (minimum + maximum) * 0.5f;
        result.rest = (maximum - minimum) * 0.5f;
        return result;
    }

    // variable번째 변수를 따라 변하는 범위다.
    static Affine Variable(const T& minimum, const T& maximum, uint32 variable) noexcept {
        Affine result;
        result.center = (minimum + maximum) * 0.5f;
        result.terms[variable] = (maximum - minimum) * 0.5f;
        return result;
    }

    // 가운데에서 가장 멀리 벗어나는 크기다.
    T Extent() const noexcept {
        T extent = rest;
        for (const T& term : terms) {
            extent += AffineAbs(term);
        }

        return extent;
    }

    T Minimum() const noexcept {
        return center - Extent();
    }

    T Maximum() const noexcept {
        return center + Extent();
    }

    Affine operator+(const Affine& other) const noexcept {
        Affine result;
        result.center = center + other.center;
        result.rest = rest + other.rest;
        for (uint32 index = 0; index < AffineVariables; ++index) {
            result.terms[index] = terms[index] + other.terms[index];
        }

        return result;
    }

    Affine operator-(const Affine& other) const noexcept {
        Affine result;
        result.center = center - other.center;
        result.rest = rest + other.rest;
        for (uint32 index = 0; index < AffineVariables; ++index) {
            result.terms[index] = terms[index] - other.terms[index];
        }

        return result;
    }

    Affine<T> operator*(const Affine<float>& scale) const noexcept {
        Affine result;
        result.center = center * scale.center;
        result.rest = rest * math::Abs(scale.center) + AffineAbs(center) * scale.rest +
                      Extent() * scale.Extent();
        for (uint32 index = 0; index < AffineVariables; ++index) {
            result.terms[index] = terms[index] * scale.center + center * scale.terms[index];
        }

        return result;
    }
};

inline Affine<float> LengthSquared(const Affine<Vec3>& value) noexcept {
    Affine<float> result;
    // 벗어난 만큼의 제곱은 [0, |Extent|²] 안이다. 나머지는 성분마다 부호가 다를 수 있어 절댓값으로
    // 곱한다.
    const float square = value.Extent().LengthSquared() * 0.5f;
    result.center = value.center.LengthSquared() + square;
    result.rest = 2.0f * Dot(value.center.GetAbs(), value.rest) + square;
    for (uint32 index = 0; index < AffineVariables; ++index) {
        result.terms[index] = 2.0f * Dot(value.center, value.terms[index]);
    }

    return result;
}

// 1차식 slope × x + offset ± error로 바꾼다.
inline Affine<float> AffineMap(const Affine<float>& x, float slope, float offset,
                               float error) noexcept {
    Affine<float> result;
    result.center = slope * x.center + offset;
    result.rest = math::Abs(slope) * x.rest + error;
    for (uint32 index = 0; index < AffineVariables; ++index) {
        result.terms[index] = slope * x.terms[index];
    }

    return result;
}

// [low, high]로 자른다.
inline Affine<float> AffineClamp(const Affine<float>& x, float low, float high) noexcept {
    const float minimum = x.Minimum();
    const float maximum = x.Maximum();
    if (minimum >= low && maximum <= high) {
        return x;
    }

    if (maximum <= low || minimum >= high) {
        return Affine<float>::Constant(maximum <= low ? low : high);
    }

    const float from = math::Max(minimum, low);
    const float to = math::Min(maximum, high);
    const float slope = (to - from) / (maximum - minimum);
    const float offset = 0.5f * (1.0f - slope) * (from + to);
    return AffineMap(x, slope, offset, 0.5f * (1.0f - slope) * (to - from));
}

// 1 / sqrt(x)다. x는 [low, high]로 자른 값이고 low는 0보다 크다.
inline Affine<float> AffineInverseSqrt(const Affine<float>& x, float low, float high) noexcept {
    const float from = math::Clamp(x.Minimum(), low, high);
    const float to = math::Clamp(x.Maximum(), low, high);
    const float atFrom = 1.0f / math::Sqrt(from);
    const float atTo = 1.0f / math::Sqrt(to);
    // 오른쪽 끝의 기울기를 쓰면 식과의 차이가 한쪽으로만 변해 양 끝이 최대와 최소다.
    const float slope = -0.5f * atTo * atTo * atTo;
    const float offset = 0.5f * (atFrom + atTo - slope * (from + to));
    const float error = math::Abs(0.5f * (atFrom - atTo - slope * (from - to)));
    return AffineMap(x, slope, offset, error);
}

} // namespace rocks::polyte_build
