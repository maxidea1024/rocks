#include <Base/Types.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringView.h>
#include <Launch/EntryPoint.h>
#include <Platform/File.h>
#include <Platform/PlatformMath.h>

#include <stdarg.h>
#include <stdio.h>

// GGX LTC(linearly transformed cosine) 표 맞춤 도구다(Docs/Design/Renderer 32.14절 RS9e2a — Heitz
// 외 2016 "Real-Time Polygonal-Light Shading with Linearly Transformed Cosines"의 맞춤 절차). rect
// light 반사 (UE RectGGXApproxLTC 자리)가 읽는 표 둘을 C++ 소스로 표준 출력에 쓴다:
// - 역행렬 표(칸마다 float 넷 x, y, z, w — 접선 틀에서 행 (x, 0, z), (0, 1, 0), (y, 0, w), 가운데
// 칸 1로
//   정규화)와
// - 진폭 표(칸마다 float 둘 — x = ∫ f cos dω(F = 1), y = ∫ f cos (1 − V·H)⁵ dω).
// 칸 번호 = roughness 번호 + cos 번호 × 64이고 칸 중심은 roughness = i/63, √(1 − N·V) = j/63이다(UE
// GetRectLTC_GGX의 UV 규칙). BRDF는 Rocks 점 광원 반사와 같은 D_GGX × Vis_SmithJointApprox × N·L(a2
// = roughness⁴)이다. 표본은 고정 격자라 같은 빌드면 출력이 byte까지 같다.
//
// 사용(Release 권장 — 수 분):
//   LtcFit Engine/Source/Runtime/Renderer/Private/LtcGgxTable.h
namespace rocks::ltcfit {

// 표 한 변의 칸 수다(UE GGX_LTC_Size와 같다).
constexpr uint32 TableSize = 64;
// GGX α 하한(Heitz MIN_ALPHA)이다 — roughness 0 칸이 델타 분포가 되지 않게 한다.
constexpr double MinAlpha = 0.00001;
// 시선 천정각 상한(rad, Heitz 1.57)이다 — N·V = 0 칸이 퇴화하지 않게 한다.
constexpr double MaxViewTheta = 1.57;
// 오차 적분 격자(한 변, Heitz Nsample 32)와 평균 항 적분 격자(한 변 — 진폭은 표에 그대로 들어가 더
// 촘촘히)다.
constexpr uint32 ErrorSamples = 32;
constexpr uint32 AverageSamples = 256;
// Nelder–Mead 초기 simplex 폭·수렴 문턱·반복 상한이다(Heitz fitLTC 값).
constexpr double SimplexDelta = 0.05;
constexpr double FitTolerance = 1e-5;
constexpr uint32 FitIterations = 100;
// 행렬 대각 하한(Heitz FitLTC::update)이다.
constexpr double MinDiagonal = 1e-7;

constexpr double Pi = 3.14159265358979323846;

struct Vec {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

Vec Add(const Vec& a, const Vec& b) noexcept {
    return Vec{a.x + b.x, a.y + b.y, a.z + b.z};
}

Vec Scale(const Vec& a, double s) noexcept {
    return Vec{a.x * s, a.y * s, a.z * s};
}

double Dot(const Vec& a, const Vec& b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

double Length(const Vec& a) noexcept {
    return platform::PlatformMath::Sqrt(Dot(a, a));
}

Vec Normalize(const Vec& a) noexcept {
    return Scale(a, 1.0 / Length(a));
}

// 행 우선 3×3 행렬이다(m[행][열] — 곱은 열 벡터).
struct Matrix {
    double m[3][3] = {};
};

Vec Mul(const Matrix& a, const Vec& v) noexcept {
    return Vec{a.m[0][0] * v.x + a.m[0][1] * v.y + a.m[0][2] * v.z,
               a.m[1][0] * v.x + a.m[1][1] * v.y + a.m[1][2] * v.z,
               a.m[2][0] * v.x + a.m[2][1] * v.y + a.m[2][2] * v.z};
}

Matrix Mul(const Matrix& a, const Matrix& b) noexcept {
    Matrix result;
    for (uint32 row = 0; row < 3; ++row) {
        for (uint32 column = 0; column < 3; ++column) {
            for (uint32 k = 0; k < 3; ++k) {
                result.m[row][column] += a.m[row][k] * b.m[k][column];
            }
        }
    }

    return result;
}

double Determinant(const Matrix& a) noexcept {
    return a.m[0][0] * (a.m[1][1] * a.m[2][2] - a.m[1][2] * a.m[2][1]) -
           a.m[0][1] * (a.m[1][0] * a.m[2][2] - a.m[1][2] * a.m[2][0]) +
           a.m[0][2] * (a.m[1][0] * a.m[2][1] - a.m[1][1] * a.m[2][0]);
}

Matrix Inverse(const Matrix& a) noexcept {
    const double inverseDeterminant = 1.0 / Determinant(a);
    Matrix result;
    result.m[0][0] = (a.m[1][1] * a.m[2][2] - a.m[1][2] * a.m[2][1]) * inverseDeterminant;
    result.m[0][1] = (a.m[0][2] * a.m[2][1] - a.m[0][1] * a.m[2][2]) * inverseDeterminant;
    result.m[0][2] = (a.m[0][1] * a.m[1][2] - a.m[0][2] * a.m[1][1]) * inverseDeterminant;
    result.m[1][0] = (a.m[1][2] * a.m[2][0] - a.m[1][0] * a.m[2][2]) * inverseDeterminant;
    result.m[1][1] = (a.m[0][0] * a.m[2][2] - a.m[0][2] * a.m[2][0]) * inverseDeterminant;
    result.m[1][2] = (a.m[0][2] * a.m[1][0] - a.m[0][0] * a.m[1][2]) * inverseDeterminant;
    result.m[2][0] = (a.m[1][0] * a.m[2][1] - a.m[1][1] * a.m[2][0]) * inverseDeterminant;
    result.m[2][1] = (a.m[0][1] * a.m[2][0] - a.m[0][0] * a.m[2][1]) * inverseDeterminant;
    result.m[2][2] = (a.m[0][0] * a.m[1][1] - a.m[0][1] * a.m[1][0]) * inverseDeterminant;
    return result;
}

// GGX 반사 × N·L(F = 1)과 NDF 표본 pdf다(셰이더 ForwardSpecularGgx의 D·Vis 몫 — a2 = α²).
double EvaluateBrdf(const Vec& V, const Vec& L, double alpha, double& pdf) noexcept {
    pdf = 0.0;
    if (V.z <= 0.0 || L.z <= 0.0) {
        return 0.0;
    }

    const Vec H = Normalize(Add(V, L));
    const double NoH = H.z;
    const double VoH = Dot(V, H);
    const double NoV = V.z;
    const double NoL = L.z;
    const double a2 = alpha * alpha;
    const double d = (NoH * a2 - NoH) * NoH + 1.0;
    const double distribution = a2 / (Pi * d * d);
    const double visibilityV = NoL * (NoV * (1.0 - alpha) + alpha);
    const double visibilityL = NoV * (NoL * (1.0 - alpha) + alpha);
    const double visibility = 0.5 / (visibilityV + visibilityL);
    pdf = distribution * NoH / (4.0 * VoH);
    return distribution * visibility * NoL;
}

// GGX NDF 표본 방향이다(반사 L).
Vec SampleBrdf(const Vec& V, double alpha, double u1, double u2) noexcept {
    const double phi = 2.0 * Pi * u1;
    const double a2 = alpha * alpha;
    const double cosTheta = platform::PlatformMath::Sqrt((1.0 - u2) / (1.0 + (a2 - 1.0) * u2));
    const double sinTheta = platform::PlatformMath::Sqrt(math::Max(0.0, 1.0 - cosTheta * cosTheta));
    const Vec H{sinTheta * platform::PlatformMath::Cos(phi),
                sinTheta * platform::PlatformMath::Sin(phi), cosTheta};
    return Add(Scale(H, 2.0 * Dot(V, H)), Scale(V, -1.0));
}

// LTC 분포다: 틀 X·Y·Z와 축척 m11·m22·기울기 m13으로 M = [X Y Z] × [[m11, 0, m13], [0, m22, 0], [0,
// 0, 1]].
struct Ltc {
    double m11 = 1.0;
    double m22 = 1.0;
    double m13 = 0.0;
    double magnitude = 1.0;
    double fresnel = 0.0;
    Vec X{1.0, 0.0, 0.0};
    Vec Y{0.0, 1.0, 0.0};
    Vec Z{0.0, 0.0, 1.0};
    Matrix M;
    Matrix invM;
    double detM = 1.0;

    void Update() noexcept {
        Matrix frame;
        frame.m[0][0] = X.x;
        frame.m[1][0] = X.y;
        frame.m[2][0] = X.z;
        frame.m[0][1] = Y.x;
        frame.m[1][1] = Y.y;
        frame.m[2][1] = Y.z;
        frame.m[0][2] = Z.x;
        frame.m[1][2] = Z.y;
        frame.m[2][2] = Z.z;
        Matrix shape;
        shape.m[0][0] = m11;
        shape.m[0][2] = m13;
        shape.m[1][1] = m22;
        shape.m[2][2] = 1.0;
        M = Mul(frame, shape);
        invM = Inverse(M);
        detM = math::Abs(Determinant(M));
    }

    double Evaluate(const Vec& L) const noexcept {
        const Vec original = Normalize(Mul(invM, L));
        const double length = Length(Mul(M, original));
        const double jacobian = detM / (length * length * length);
        const double distribution = math::Max(0.0, original.z) / Pi;
        return magnitude * distribution / jacobian;
    }

    Vec Sample(double u1, double u2) const noexcept {
        const double theta = platform::PlatformMath::Acos(platform::PlatformMath::Sqrt(u1));
        const double phi = 2.0 * Pi * u2;
        const Vec direction{platform::PlatformMath::Sin(theta) * platform::PlatformMath::Cos(phi),
                            platform::PlatformMath::Sin(theta) * platform::PlatformMath::Sin(phi),
                            platform::PlatformMath::Cos(theta)};
        return Normalize(Mul(M, direction));
    }
};

// BRDF 평균 항이다(Heitz computeAvgTerms): 반사율·Fresnel 몫·평균 방향(xz 평면).
void AverageTerms(const Vec& V, double alpha, double& norm, double& fresnel,
                  Vec& direction) noexcept {
    norm = 0.0;
    fresnel = 0.0;
    direction = Vec{};
    for (uint32 j = 0; j < AverageSamples; ++j) {
        for (uint32 i = 0; i < AverageSamples; ++i) {
            const double u1 = (i + 0.5) / AverageSamples;
            const double u2 = (j + 0.5) / AverageSamples;
            const Vec L = SampleBrdf(V, alpha, u1, u2);
            double pdf = 0.0;
            const double value = EvaluateBrdf(V, L, alpha, pdf);
            if (pdf > 0.0) {
                const double weight = value / pdf;
                const Vec H = Normalize(Add(V, L));
                const double fc = 1.0 - math::Max(Dot(V, H), 0.0);
                norm += weight;
                fresnel += weight * fc * fc * fc * fc * fc;
                direction = Add(direction, Scale(L, weight));
            }
        }
    }

    const double count = static_cast<double>(AverageSamples) * AverageSamples;
    norm /= count;
    fresnel /= count;
    direction.y = 0.0;
    direction = Normalize(direction);
}

// BRDF와 LTC의 차이 세제곱을 두 분포 표본(MIS)으로 적분한다(Heitz computeError).
double FitError(const Ltc& ltc, const Vec& V, double alpha) noexcept {
    double error = 0.0;
    for (uint32 j = 0; j < ErrorSamples; ++j) {
        for (uint32 i = 0; i < ErrorSamples; ++i) {
            const double u1 = (i + 0.5) / ErrorSamples;
            const double u2 = (j + 0.5) / ErrorSamples;
            const Vec samples[2] = {ltc.Sample(u1, u2), SampleBrdf(V, alpha, u1, u2)};
            for (const Vec& L : samples) {
                double pdfBrdf = 0.0;
                const double brdf = EvaluateBrdf(V, L, alpha, pdfBrdf);
                const double value = ltc.Evaluate(L);
                const double pdfLtc = value / ltc.magnitude;
                const double difference = math::Abs(brdf - value);
                const double denominator = pdfLtc + pdfBrdf;
                if (denominator > 0.0) {
                    error += difference * difference * difference / denominator;
                }
            }
        }
    }

    return error / (static_cast<double>(ErrorSamples) * ErrorSamples);
}

// 맞춤 인자 셋(m11, m22, m13 — 등방 칸은 m11 = m22, m13 = 0)을 LTC에 넣는다(Heitz FitLTC::update).
void Apply(Ltc& ltc, const double* parameters, bool isotropic) noexcept {
    const double m11 = math::Max(parameters[0], MinDiagonal);
    const double m22 = math::Max(parameters[1], MinDiagonal);
    ltc.m11 = m11;
    ltc.m22 = isotropic ? m11 : m22;
    ltc.m13 = isotropic ? 0.0 : parameters[2];
    ltc.Update();
}

double FitCost(Ltc& ltc, const double* parameters, bool isotropic, const Vec& V,
               double alpha) noexcept {
    Apply(ltc, parameters, isotropic);
    return FitError(ltc, V, alpha);
}

// 3차원 Nelder–Mead 최소화다(반사 1, 확장 2, 수축 0.5, 축소 0.5).
void Fit(Ltc& ltc, const Vec& V, double alpha, bool isotropic) noexcept {
    constexpr uint32 Dimensions = 3;
    double points[Dimensions + 1][Dimensions] = {};
    double costs[Dimensions + 1] = {};
    const double start[Dimensions] = {ltc.m11, ltc.m22, ltc.m13};
    for (uint32 vertex = 0; vertex <= Dimensions; ++vertex) {
        for (uint32 axis = 0; axis < Dimensions; ++axis) {
            points[vertex][axis] = start[axis] + (vertex == axis + 1 ? SimplexDelta : 0.0);
        }

        costs[vertex] = FitCost(ltc, points[vertex], isotropic, V, alpha);
    }

    for (uint32 iteration = 0; iteration < FitIterations; ++iteration) {
        // 비용 오름차순 정렬(삽입 정렬 — 점 넷)이다.
        for (uint32 i = 1; i <= Dimensions; ++i) {
            for (uint32 j = i; j > 0 && costs[j] < costs[j - 1]; --j) {
                double swapped[Dimensions];
                for (uint32 axis = 0; axis < Dimensions; ++axis) {
                    swapped[axis] = points[j][axis];
                    points[j][axis] = points[j - 1][axis];
                    points[j - 1][axis] = swapped[axis];
                }

                const double cost = costs[j];
                costs[j] = costs[j - 1];
                costs[j - 1] = cost;
            }
        }

        if (math::Abs(costs[Dimensions] - costs[0]) <= FitTolerance * math::Abs(costs[0])) {
            break;
        }

        double centroid[Dimensions] = {};
        for (uint32 vertex = 0; vertex < Dimensions; ++vertex) {
            for (uint32 axis = 0; axis < Dimensions; ++axis) {
                centroid[axis] += points[vertex][axis] / Dimensions;
            }
        }

        double reflected[Dimensions];
        for (uint32 axis = 0; axis < Dimensions; ++axis) {
            reflected[axis] = 2.0 * centroid[axis] - points[Dimensions][axis];
        }

        const double reflectedCost = FitCost(ltc, reflected, isotropic, V, alpha);
        double* worst = points[Dimensions];
        if (reflectedCost < costs[0]) {
            double expanded[Dimensions];
            for (uint32 axis = 0; axis < Dimensions; ++axis) {
                expanded[axis] = 3.0 * centroid[axis] - 2.0 * points[Dimensions][axis];
            }

            const double expandedCost = FitCost(ltc, expanded, isotropic, V, alpha);
            const bool useExpanded = expandedCost < reflectedCost;
            for (uint32 axis = 0; axis < Dimensions; ++axis) {
                worst[axis] = useExpanded ? expanded[axis] : reflected[axis];
            }

            costs[Dimensions] = useExpanded ? expandedCost : reflectedCost;
            continue;
        }

        if (reflectedCost < costs[Dimensions - 1]) {
            for (uint32 axis = 0; axis < Dimensions; ++axis) {
                worst[axis] = reflected[axis];
            }

            costs[Dimensions] = reflectedCost;
            continue;
        }

        const bool outside = reflectedCost < costs[Dimensions];
        double contracted[Dimensions];
        for (uint32 axis = 0; axis < Dimensions; ++axis) {
            const double target = outside ? reflected[axis] : worst[axis];
            contracted[axis] = centroid[axis] + 0.5 * (target - centroid[axis]);
        }

        const double contractedCost = FitCost(ltc, contracted, isotropic, V, alpha);
        if (contractedCost < math::Min(reflectedCost, costs[Dimensions])) {
            for (uint32 axis = 0; axis < Dimensions; ++axis) {
                worst[axis] = contracted[axis];
            }

            costs[Dimensions] = contractedCost;
            continue;
        }

        for (uint32 vertex = 1; vertex <= Dimensions; ++vertex) {
            for (uint32 axis = 0; axis < Dimensions; ++axis) {
                points[vertex][axis] =
                    points[0][axis] + 0.5 * (points[vertex][axis] - points[0][axis]);
            }

            costs[vertex] = FitCost(ltc, points[vertex], isotropic, V, alpha);
        }
    }

    uint32 best = 0;
    for (uint32 vertex = 1; vertex <= Dimensions; ++vertex) {
        best = costs[vertex] < costs[best] ? vertex : best;
    }

    Apply(ltc, points[best], isotropic);
}

// float 정규 최소값(FLT_MIN)이다. 이보다 작은 값은 0으로 쓴다(float denormal·범위 밖 리터럴 없음 —
// GPU 반정밀 표에서는 어차피 0이다).
constexpr double FloatNormalMin = 1.17549435e-38;

double FlushTiny(double value) noexcept {
    return math::Abs(value) < FloatNormalMin ? 0.0 : value;
}

struct Cell {
    double inverse[4] = {};
    double amplitude[2] = {};
};

Cell cells[TableSize * TableSize];

// 출력 C++ 소스 크기 상한(byte — 칸마다 행렬 한 줄 약 70자·진폭 한 줄 약 36자)이다.
constexpr usize OutputCapacity = 1u << 20;

// 고정 버퍼 위 printf식 덧붙이기다. 넘치면 overflow를 세운다.
struct Text {
    char bytes[OutputCapacity];
    usize size = 0;
    bool overflow = false;

    __attribute__((format(printf, 2, 3))) void Append(const char* format, ...) noexcept {
        va_list arguments;
        va_start(arguments, format);
        const int written = vsnprintf(bytes + size, OutputCapacity - size, format, arguments);
        va_end(arguments);
        if (written < 0 || static_cast<usize>(written) >= OutputCapacity - size) {
            overflow = true;
            return;
        }

        size += static_cast<usize>(written);
    }
};

int RunMain(launch::ApplicationContext& context) noexcept {
    if (context.Arguments().Size() != 1) {
        printf("usage: LtcFit <output header path>\n");
        return 1;
    }

    // roughness가 큰 칸부터(넓은 분포가 좋은 시작점), 같은 roughness 안에서는 시선 천정각 순으로
    // 맞추고 앞 칸 결과로 다음 칸을 시작한다(Heitz fitTab).
    Ltc ltc;
    double previousRowM11 = 1.0;
    double previousRowM22 = 1.0;
    for (uint32 a = TableSize; a-- > 0;) {
        for (uint32 t = 0; t < TableSize; ++t) {
            const double roughness = static_cast<double>(a) / (TableSize - 1);
            const double alpha = math::Max(roughness * roughness, MinAlpha);
            const double s = static_cast<double>(t) / (TableSize - 1);
            const double theta = math::Min(MaxViewTheta, platform::PlatformMath::Acos(1.0 - s * s));
            const Vec V{platform::PlatformMath::Sin(theta), 0.0,
                        platform::PlatformMath::Cos(theta)};
            Vec direction;
            AverageTerms(V, alpha, ltc.magnitude, ltc.fresnel, direction);
            bool isotropic = false;
            if (t == 0) {
                ltc.X = Vec{1.0, 0.0, 0.0};
                ltc.Y = Vec{0.0, 1.0, 0.0};
                ltc.Z = Vec{0.0, 0.0, 1.0};
                ltc.m11 = previousRowM11;
                ltc.m22 = previousRowM22;
                ltc.m13 = 0.0;
                isotropic = true;
            } else {
                ltc.X = Vec{direction.z, 0.0, -direction.x};
                ltc.Y = Vec{0.0, 1.0, 0.0};
                ltc.Z = direction;
            }

            ltc.Update();
            Fit(ltc, V, alpha, isotropic);
            if (t == 0) {
                previousRowM11 = ltc.m11;
                previousRowM22 = ltc.m22;
            }

            // 역행렬을 가운데 칸 1로 정규화해 UE 배치(x = [0][0], y = [2][0], z = [0][2], w =
            // [2][2])로 둔다.
            const double middle = ltc.invM.m[1][1];
            Cell& cell = cells[a + t * TableSize];
            cell.inverse[0] = FlushTiny(ltc.invM.m[0][0] / middle);
            cell.inverse[1] = FlushTiny(ltc.invM.m[2][0] / middle);
            cell.inverse[2] = FlushTiny(ltc.invM.m[0][2] / middle);
            cell.inverse[3] = FlushTiny(ltc.invM.m[2][2] / middle);
            cell.amplitude[0] = FlushTiny(ltc.magnitude);
            cell.amplitude[1] = FlushTiny(ltc.fresnel);
        }
    }

    // 출력은 LF 줄 끝 byte 그대로다(stdout text 모드의 CRLF 변환을 피한다).
    // 버퍼(1 MiB)는 stack에 두지 않는다.
    static Text out;
    out.Append("#pragma once\n\n");
    out.Append(
        "// Generated by Programs/LtcFit (Docs/Design/Renderer section 32.14 RS9e2a). Do not "
        "edit.\n");
    out.Append("// GGX LTC inverse matrix (x, y, z, w) and amplitude (albedo, Fresnel part) per "
               "cell;\n");
    out.Append("// cell = roughnessIndex + cosIndex * %u, roughness = i / %u, sqrt(1 - NoV) = j / "
               "%u.\n",
               TableSize, TableSize - 1, TableSize - 1);
    // 칸 한 줄 배치를 지킨다(clang-format이 배열을 다시 묶지 않게).
    out.Append("// clang-format off\n");
    out.Append("inline constexpr float LtcGgxInverseMatrixData[%u] = {\n",
               TableSize * TableSize * 4);
    for (const Cell& cell : cells) {
        // 지수 표기는 소수점이 늘 있어 float 리터럴 접미사 f가 유효하다(9자리 — float 왕복).
        out.Append("    %.8ef, %.8ef, %.8ef, %.8ef,\n", cell.inverse[0], cell.inverse[1],
                   cell.inverse[2], cell.inverse[3]);
    }

    out.Append("};\n");
    out.Append("inline constexpr float LtcGgxAmplitudeData[%u] = {\n", TableSize * TableSize * 2);
    for (const Cell& cell : cells) {
        out.Append("    %.8ef, %.8ef,\n", cell.amplitude[0], cell.amplitude[1]);
    }

    out.Append("};\n");
    out.Append("// clang-format on\n");
    if (out.overflow) {
        printf("LtcFit: the output buffer is too small\n");
        return 1;
    }

    const StringView path = context.Arguments()[0];
    platform::File file;
    if (!file.Open(platform::PhysicalFileSystem(), path.Data(), path.ByteCount(),
                   platform::FileOpenMode::CreateAlways)) {
        printf("LtcFit: cannot create the output file\n");
        return 1;
    }

    const bool written = static_cast<bool>(file.WriteAll(out.bytes, out.size).status);
    if (!static_cast<bool>(file.Close()) || !written) {
        printf("LtcFit: cannot write the output file\n");
        return 1;
    }

    return 0;
}

const launch::ApplicationDescription& Describe() noexcept {
    static constexpr launch::ApplicationDescription Description{
        .name = "LtcFit", .kind = launch::ApplicationKind::Tool, .run = &RunMain};
    return Description;
}

} // namespace rocks::ltcfit

ROCKS_IMPLEMENT_APPLICATION(rocks::ltcfit::Describe)
