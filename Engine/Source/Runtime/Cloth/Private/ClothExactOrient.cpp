#include "ClothExactOrient.h"

// Shewchuk "Adaptive Precision Floating-Point Arithmetic and Fast Robust Geometric Predicates"의
// 확장(expansion) 산술로 행렬식을 정확히 만든다(11.5.2절). 적응 단계의 중간 근삿값은 두지 않고,
// 첫 단계 오차 한계(o3derrboundA)로 확실한 부호만 바로 돌려준 뒤 나머지는 정확한 합으로 정한다.
// 확장은 크기 오름차순·서로 겹치지 않는 항의 합이고 0 항을 버린다.
namespace rocks::cloth_convex {

namespace {

// 2^27 + 1(double 가수 53비트를 반으로 나누는 수)이다.
constexpr double ClothOrientSplitter = 134217729.0;
// 2^−53(double 반올림 단위)이다.
constexpr double ClothOrientEpsilon = 1.1102230246251565e-16;
constexpr double ClothOrientErrorBoundA = (7.0 + 56.0 * ClothOrientEpsilon) * ClothOrientEpsilon;
// 행렬식 확장의 최대 항 수다: 차 2항 × 2항 곱 8항, 소행렬식 16항, × 2항 64항, 셋의 합 192항.
constexpr int32 ClothOrientTermsDiff = 2;
constexpr int32 ClothOrientTermsMinor = 16;
constexpr int32 ClothOrientTermsTerm = 64;
constexpr int32 ClothOrientTermsDeterminant = 192;

void ClothOrientTwoSum(double a, double b, double& sum, double& error) noexcept {
    sum = a + b;
    const double bVirtual = sum - a;
    const double aVirtual = sum - bVirtual;
    const double bRound = b - bVirtual;
    const double aRound = a - aVirtual;
    error = aRound + bRound;
}

void ClothOrientFastTwoSum(double a, double b, double& sum, double& error) noexcept {
    sum = a + b;
    const double bVirtual = sum - a;
    error = b - bVirtual;
}

void ClothOrientTwoDiff(double a, double b, double& difference, double& error) noexcept {
    difference = a - b;
    const double bVirtual = a - difference;
    const double aVirtual = difference + bVirtual;
    const double bRound = bVirtual - b;
    const double aRound = a - aVirtual;
    error = aRound + bRound;
}

void ClothOrientSplit(double a, double& high, double& low) noexcept {
    const double c = ClothOrientSplitter * a;
    const double aBig = c - a;
    high = c - aBig;
    low = a - high;
}

void ClothOrientTwoProductPresplit(double a, double b, double bHigh, double bLow, double& product,
                                   double& error) noexcept {
    product = a * b;
    double aHigh = 0.0;
    double aLow = 0.0;
    ClothOrientSplit(a, aHigh, aLow);
    const double error1 = product - (aHigh * bHigh);
    const double error2 = error1 - (aLow * bHigh);
    const double error3 = error2 - (aHigh * bLow);
    error = (aLow * bLow) - error3;
}

// h = e × b(Shewchuk scale_expansion_zeroelim). h는 2n칸 이상이다.
int32 ClothOrientScale(const double* e, int32 count, double b, double* h) noexcept {
    double bHigh = 0.0;
    double bLow = 0.0;
    ClothOrientSplit(b, bHigh, bLow);
    double q = 0.0;
    double hh = 0.0;
    ClothOrientTwoProductPresplit(e[0], b, bHigh, bLow, q, hh);
    int32 written = 0;
    if (hh != 0.0) {
        h[written++] = hh;
    }

    for (int32 index = 1; index < count; ++index) {
        double product1 = 0.0;
        double product0 = 0.0;
        ClothOrientTwoProductPresplit(e[index], b, bHigh, bLow, product1, product0);
        double sum = 0.0;
        ClothOrientTwoSum(q, product0, sum, hh);
        if (hh != 0.0) {
            h[written++] = hh;
        }

        ClothOrientFastTwoSum(product1, sum, q, hh);
        if (hh != 0.0) {
            h[written++] = hh;
        }
    }

    if (q != 0.0 || written == 0) {
        h[written++] = q;
    }

    return written;
}

// h(앞 count항) += b를 제자리에서 한다(Shewchuk grow_expansion_zeroelim). h는 count + 1칸 이상이다.
int32 ClothOrientGrow(double* h, int32 count, double b) noexcept {
    double q = b;
    int32 written = 0;
    for (int32 index = 0; index < count; ++index) {
        double sum = 0.0;
        double error = 0.0;
        ClothOrientTwoSum(q, h[index], sum, error);
        q = sum;
        if (error != 0.0) {
            h[written++] = error;
        }
    }

    if (q != 0.0 || written == 0) {
        h[written++] = q;
    }

    return written;
}

// h(앞 count항) += sign × f를 제자리에서 한다(Shewchuk expansion_sum_zeroelim1과 같은 차례의 grow).
// h는 count + fCount칸 이상이다.
int32 ClothOrientAccumulate(double* h, int32 count, const double* f, int32 fCount,
                            double sign) noexcept {
    for (int32 index = 0; index < fCount; ++index) {
        count = ClothOrientGrow(h, count, sign * f[index]);
    }

    return count;
}

// h = e × f(f는 2항). h는 4 × eCount칸 이상이다.
int32 ClothOrientMultiplyDiff(const double* e, int32 eCount, const double* f, double* h) noexcept {
    double scaled[ClothOrientTermsTerm] = {};
    int32 count = ClothOrientScale(e, eCount, f[0], h);
    const int32 scaledCount = ClothOrientScale(e, eCount, f[1], scaled);
    return ClothOrientAccumulate(h, count, scaled, scaledCount, 1.0);
}

// 소행렬식 p × q − r × s(모두 2항 차)다.
int32 ClothOrientMinor(const double* p, const double* q, const double* r, const double* s,
                       double* h) noexcept {
    double negative[ClothOrientTermsMinor] = {};
    const int32 count = ClothOrientMultiplyDiff(p, ClothOrientTermsDiff, q, h);
    const int32 negativeCount = ClothOrientMultiplyDiff(r, ClothOrientTermsDiff, s, negative);
    return ClothOrientAccumulate(h, count, negative, negativeCount, -1.0);
}

int32 ClothOrientSign(double value) noexcept {
    if (value > 0.0) {
        return 1;
    }

    if (value < 0.0) {
        return -1;
    }

    return 0;
}

int32 ClothOrientExact(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d) noexcept {
    // 차마다 [작은 항, 큰 항]이다.
    double ad[3][ClothOrientTermsDiff] = {};
    double bd[3][ClothOrientTermsDiff] = {};
    double cd[3][ClothOrientTermsDiff] = {};
    for (int32 axis = 0; axis < 3; ++axis) {
        const usize k = static_cast<usize>(axis);
        const double dk = static_cast<double>(d[k]);
        ClothOrientTwoDiff(static_cast<double>(a[k]), dk, ad[axis][1], ad[axis][0]);
        ClothOrientTwoDiff(static_cast<double>(b[k]), dk, bd[axis][1], bd[axis][0]);
        ClothOrientTwoDiff(static_cast<double>(c[k]), dk, cd[axis][1], cd[axis][0]);
    }

    // det = adz(bdx·cdy − cdx·bdy) + bdz(cdx·ady − adx·cdy) + cdz(adx·bdy − bdx·ady)(Shewchuk
    // orient3d).
    double minor[ClothOrientTermsMinor] = {};
    double term[ClothOrientTermsTerm] = {};
    double determinant[ClothOrientTermsDeterminant] = {};
    int32 count = ClothOrientMinor(bd[0], cd[1], cd[0], bd[1], minor);
    count = ClothOrientMultiplyDiff(minor, count, ad[2], determinant);

    int32 minorCount = ClothOrientMinor(cd[0], ad[1], ad[0], cd[1], minor);
    int32 termCount = ClothOrientMultiplyDiff(minor, minorCount, bd[2], term);
    count = ClothOrientAccumulate(determinant, count, term, termCount, 1.0);

    minorCount = ClothOrientMinor(ad[0], bd[1], bd[0], ad[1], minor);
    termCount = ClothOrientMultiplyDiff(minor, minorCount, cd[2], term);
    count = ClothOrientAccumulate(determinant, count, term, termCount, 1.0);

    // 겹치지 않는 확장의 부호는 가장 큰(마지막) 항의 부호다.
    return ClothOrientSign(determinant[count - 1]);
}

} // namespace

int32 ClothOrient3Sign(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d) noexcept {
    const double adx = static_cast<double>(a.x) - static_cast<double>(d.x);
    const double bdx = static_cast<double>(b.x) - static_cast<double>(d.x);
    const double cdx = static_cast<double>(c.x) - static_cast<double>(d.x);
    const double ady = static_cast<double>(a.y) - static_cast<double>(d.y);
    const double bdy = static_cast<double>(b.y) - static_cast<double>(d.y);
    const double cdy = static_cast<double>(c.y) - static_cast<double>(d.y);
    const double adz = static_cast<double>(a.z) - static_cast<double>(d.z);
    const double bdz = static_cast<double>(b.z) - static_cast<double>(d.z);
    const double cdz = static_cast<double>(c.z) - static_cast<double>(d.z);

    const double bdxcdy = bdx * cdy;
    const double cdxbdy = cdx * bdy;
    const double cdxady = cdx * ady;
    const double adxcdy = adx * cdy;
    const double adxbdy = adx * bdy;
    const double bdxady = bdx * ady;
    const double determinant =
        adz * (bdxcdy - cdxbdy) + bdz * (cdxady - adxcdy) + cdz * (adxbdy - bdxady);

    const double absAdz = adz < 0.0 ? -adz : adz;
    const double absBdz = bdz < 0.0 ? -bdz : bdz;
    const double absCdz = cdz < 0.0 ? -cdz : cdz;
    const double permanent =
        ((bdxcdy < 0.0 ? -bdxcdy : bdxcdy) + (cdxbdy < 0.0 ? -cdxbdy : cdxbdy)) * absAdz +
        ((cdxady < 0.0 ? -cdxady : cdxady) + (adxcdy < 0.0 ? -adxcdy : adxcdy)) * absBdz +
        ((adxbdy < 0.0 ? -adxbdy : adxbdy) + (bdxady < 0.0 ? -bdxady : bdxady)) * absCdz;
    const double errorBound = ClothOrientErrorBoundA * permanent;
    if (determinant > errorBound || -determinant > errorBound) {
        return ClothOrientSign(determinant);
    }

    return ClothOrientExact(a, b, c, d);
}

} // namespace rocks::cloth_convex
