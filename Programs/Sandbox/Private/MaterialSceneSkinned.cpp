#include "MaterialSceneSkinned.h"

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <stdio.h>
#include <string.h>

// 장면 W(skinned 메시 — Docs/Design/Renderer 38.5a절 RS12a) 기하·pose·CPU skinning·대조다.
namespace sandbox {

namespace {

// 본 마디 경계(본 0 → 1 → 2 가중치가 바뀌는 z)다.
constexpr double SkinnedSceneBlendStart = 20.0;
constexpr double SkinnedSceneBlendMiddle = 60.0;
constexpr double SkinnedSceneBlendEnd = 100.0;
constexpr double SkinnedSceneBlendSpan = 40.0;
// pose: 본 1·2 회전 축 높이·각과 본 2 이동(cm)이다.
constexpr double SkinnedScenePivot1 = 40.0;
constexpr double SkinnedScenePivot2 = 80.0;
constexpr double SkinnedSceneAngle1Degrees = 25.0;
constexpr double SkinnedSceneAngle2Degrees = 30.0;
constexpr double SkinnedSceneBone2ShiftY = 5.0;
// 가중치 byte 합이다(UByte4Unorm — 셰이더가 /255로 읽는다).
constexpr double SkinnedSceneWeightTotal = 255.0;
// 대조 허용: 깊이(reversed-Z float), 장면 색(절대 + 상대), GBuffer A 법선(10비트 단계), 이산 판정
// 경계 비율 상한, 기둥·움직인 픽셀 하한이다.
constexpr double SkinnedSceneDepthTolerance = 1.0e-5;
constexpr double SkinnedSceneColorAbsolute = 0.01;
constexpr double SkinnedSceneColorRelative = 0.03;
constexpr rocks::uint32 SkinnedSceneNormalSteps = 3;
constexpr double SkinnedSceneMismatchFraction = 0.01;
constexpr rocks::uint32 SkinnedSceneMinCovered = 1000;
constexpr rocks::uint32 SkinnedSceneMinMoved = 300;
constexpr double SkinnedSceneMovedDepth = 1.0e-4;
constexpr rocks::uint32 SkinnedSceneTenBitMax = 1023;
constexpr rocks::uint32 SkinnedSceneTenBits = 10;

// 행 벡터(p·M) affine이다: 선형 3×3(행 0–2)과 이동(행 3).
struct SkinnedAffine {
    double m[4][3] = {};
};

SkinnedAffine AffineIdentity() noexcept {
    SkinnedAffine a;
    a.m[0][0] = 1.0;
    a.m[1][1] = 1.0;
    a.m[2][2] = 1.0;
    return a;
}

// 높이 pivot(z)의 X 축 회전이다: p′ = (p − pivot)·R + pivot.
SkinnedAffine AffineRotateX(double degrees, double pivot) noexcept {
    const double radians = rocks::math::DegreesToRadians(degrees);
    const double c = rocks::math::Cos(radians);
    const double s = rocks::math::Sin(radians);
    SkinnedAffine a;
    a.m[0][0] = 1.0;
    a.m[1][1] = c;
    a.m[1][2] = s;
    a.m[2][1] = -s;
    a.m[2][2] = c;
    // 이동 = pivot − pivot·R (pivot = (0, 0, z)).
    a.m[3][0] = 0.0;
    a.m[3][1] = -(pivot * a.m[2][1]);
    a.m[3][2] = pivot - pivot * a.m[2][2];
    return a;
}

// a 다음 b(p·a·b)다.
SkinnedAffine AffineThen(const SkinnedAffine& a, const SkinnedAffine& b) noexcept {
    SkinnedAffine r;
    for (int row = 0; row < 4; ++row) {
        for (int column = 0; column < 3; ++column) {
            double sum = row == 3 ? b.m[3][column] : 0.0;
            for (int k = 0; k < 3; ++k) {
                sum += a.m[row][k] * b.m[k][column];
            }

            r.m[row][column] = sum;
        }
    }

    return r;
}

rocks::render::RenderSkinBone BoneOf(const SkinnedAffine& a) noexcept {
    rocks::render::RenderSkinBone bone;
    for (int column = 0; column < 3; ++column) {
        for (int row = 0; row < 4; ++row) {
            bone.columns[column][row] = static_cast<float>(a.m[row][column]);
        }
    }

    return bone;
}

// 높이 z의 두 본과 byte 가중치다(마디 사이는 선형, 합 255).
void WeightsAt(double z, rocks::uint8 (&bones)[2], rocks::uint8 (&weights)[2]) noexcept {
    rocks::uint8 first = 0;
    rocks::uint8 second = 1;
    double t = 0.0;
    if (z >= SkinnedSceneBlendEnd) {
        first = 2;
        second = 1;
    } else if (z >= SkinnedSceneBlendMiddle) {
        first = 1;
        second = 2;
        t = (z - SkinnedSceneBlendMiddle) / SkinnedSceneBlendSpan;
    } else if (z > SkinnedSceneBlendStart) {
        t = (z - SkinnedSceneBlendStart) / SkinnedSceneBlendSpan;
    }

    const rocks::uint8 secondWeight = static_cast<rocks::uint8>(rocks::math::Round(t * 255.0));
    bones[0] = first;
    bones[1] = second;
    weights[0] = static_cast<rocks::uint8>(255 - secondWeight);
    weights[1] = secondWeight;
}

double HalfAt(const rocks::Array<rocks::uint8>& bytes, rocks::usize index) noexcept {
    rocks::uint16 half = 0;
    memcpy(&half, bytes.Data() + index * 2, sizeof(half));
    return rocks::Float16{half}.ToFloat();
}

double FloatAt(const rocks::Array<rocks::uint8>& bytes, rocks::usize index) noexcept {
    float value = 0.0f;
    memcpy(&value, bytes.Data() + index * sizeof(float), sizeof(float));
    return value;
}

rocks::uint32 TenBitAt(const rocks::Array<rocks::uint8>& bytes, rocks::usize pixel,
                       rocks::uint32 channel) noexcept {
    rocks::uint32 packed = 0;
    memcpy(&packed, bytes.Data() + pixel * sizeof(rocks::uint32), sizeof(packed));
    return (packed >> (channel * SkinnedSceneTenBits)) & SkinnedSceneTenBitMax;
}

} // namespace

bool BuildSkinnedSceneGeometry(rocks::uint32 influences, double frontSign,
                               SkinnedSceneGeometry& out) noexcept {
    out.vertices.Clear();
    out.indices.Clear();
    const auto addVertex = [&](const rocks::Vec3d& position, const rocks::Vec3d& normal,
                               const rocks::Vec3d& tangent, double u, double v) noexcept {
        SkinnedSceneVertex vertex;
        vertex.position = position;
        vertex.normal = normal;
        vertex.tangent = tangent;
        vertex.u = u;
        vertex.v = v;
        rocks::uint8 bones[2];
        rocks::uint8 weights[2];
        WeightsAt(position.z, bones, weights);
        if (influences > 4) {
            // 영향 8개: 가중치를 앞 칸과 둘째 벌 칸으로 나눈다(합은 그대로).
            vertex.bones[0] = bones[0];
            vertex.bones[1] = bones[1];
            vertex.bones[4] = bones[0];
            vertex.bones[5] = bones[1];
            vertex.weights[0] = static_cast<rocks::uint8>(weights[0] / 2);
            vertex.weights[4] = static_cast<rocks::uint8>(weights[0] - weights[0] / 2);
            vertex.weights[1] = static_cast<rocks::uint8>(weights[1] / 2);
            vertex.weights[5] = static_cast<rocks::uint8>(weights[1] - weights[1] / 2);
        } else {
            vertex.bones[0] = bones[0];
            vertex.bones[1] = bones[1];
            vertex.weights[0] = weights[0];
            vertex.weights[1] = weights[1];
        }

        return out.vertices.TryPushBack(vertex).IsOk();
    };
    // 삼각형 하나다(면 법선 쪽이 앞면이 되게 감김을 맞춘다).
    const auto addTriangle = [&](rocks::uint16 a, rocks::uint16 b, rocks::uint16 c,
                                 const rocks::Vec3d& outward) noexcept {
        const rocks::Vec3d e1 = out.vertices[b].position - out.vertices[a].position;
        const rocks::Vec3d e2 = out.vertices[c].position - out.vertices[a].position;
        const bool flip = rocks::Dot(rocks::Cross(e1, e2) * frontSign, outward) < 0.0;
        return out.indices.TryPushBack(a).IsOk() && out.indices.TryPushBack(flip ? c : b).IsOk() &&
               out.indices.TryPushBack(flip ? b : c).IsOk();
    };

    const double h = SkinnedSceneHalfWidth;
    const double step = SkinnedSceneHeight / SkinnedSceneSegments;
    // 옆면 넷: 바깥 법선과 면 위 가로 축이다.
    const rocks::Vec3d sideNormals[4] = {rocks::Vec3d(1, 0, 0), rocks::Vec3d(-1, 0, 0),
                                         rocks::Vec3d(0, 1, 0), rocks::Vec3d(0, -1, 0)};
    const rocks::Vec3d sideAxes[4] = {rocks::Vec3d(0, 1, 0), rocks::Vec3d(0, 1, 0),
                                      rocks::Vec3d(1, 0, 0), rocks::Vec3d(1, 0, 0)};
    for (int side = 0; side < 4; ++side) {
        const rocks::uint16 first = static_cast<rocks::uint16>(out.vertices.Size());
        for (rocks::uint32 row = 0; row <= SkinnedSceneSegments; ++row) {
            for (int column = 0; column < 2; ++column) {
                const rocks::Vec3d position = sideNormals[side] * h +
                                              sideAxes[side] * (column == 0 ? -h : h) +
                                              rocks::Vec3d(0.0, 0.0, step * row);
                if (!addVertex(position, sideNormals[side], rocks::Vec3d(0, 0, 1), column,
                               static_cast<double>(row) / SkinnedSceneSegments)) {
                    return false;
                }
            }
        }

        for (rocks::uint32 row = 0; row < SkinnedSceneSegments; ++row) {
            const auto at = [&](rocks::uint32 r, rocks::uint32 c) noexcept {
                return static_cast<rocks::uint16>(first + r * 2 + c);
            };
            if (!addTriangle(at(row, 0), at(row, 1), at(row + 1, 1), sideNormals[side]) ||
                !addTriangle(at(row, 0), at(row + 1, 1), at(row + 1, 0), sideNormals[side])) {
                return false;
            }
        }
    }

    // 위·아래 뚜껑이다.
    for (int cap = 0; cap < 2; ++cap) {
        const double z = cap == 0 ? 0.0 : SkinnedSceneHeight;
        const rocks::Vec3d normal(0.0, 0.0, cap == 0 ? -1.0 : 1.0);
        const rocks::uint16 first = static_cast<rocks::uint16>(out.vertices.Size());
        const double corners[4][2] = {{-h, -h}, {h, -h}, {h, h}, {-h, h}};
        for (const auto& corner : corners) {
            if (!addVertex(rocks::Vec3d(corner[0], corner[1], z), normal, rocks::Vec3d(1, 0, 0),
                           (corner[0] + h) / (2.0 * h), (corner[1] + h) / (2.0 * h))) {
                return false;
            }
        }

        if (!addTriangle(first, static_cast<rocks::uint16>(first + 1),
                         static_cast<rocks::uint16>(first + 2), normal) ||
            !addTriangle(first, static_cast<rocks::uint16>(first + 2),
                         static_cast<rocks::uint16>(first + 3), normal)) {
            return false;
        }
    }

    return true;
}

void SkinnedScenePose(rocks::render::RenderSkinBone (&bones)[SkinnedSceneBones]) noexcept {
    const SkinnedAffine bone1 = AffineRotateX(SkinnedSceneAngle1Degrees, SkinnedScenePivot1);
    SkinnedAffine local2 = AffineRotateX(SkinnedSceneAngle2Degrees, SkinnedScenePivot2);
    local2.m[3][1] += SkinnedSceneBone2ShiftY;
    bones[0] = BoneOf(AffineIdentity());
    bones[1] = BoneOf(bone1);
    bones[2] = BoneOf(AffineThen(local2, bone1));
}

void SkinSkinnedSceneVertex(const SkinnedSceneVertex& vertex,
                            const rocks::render::RenderSkinBone (&bones)[SkinnedSceneBones],
                            rocks::Vec3d& position, rocks::Vec3d& normal,
                            rocks::Vec3d& tangent) noexcept {
    double blend[3][4] = {};
    for (int slot = 0; slot < 8; ++slot) {
        const double weight = vertex.weights[slot] / SkinnedSceneWeightTotal;
        if (weight == 0.0) {
            continue;
        }

        const rocks::render::RenderSkinBone& bone = bones[vertex.bones[slot]];
        for (int column = 0; column < 3; ++column) {
            for (int row = 0; row < 4; ++row) {
                blend[column][row] += weight * static_cast<double>(bone.columns[column][row]);
            }
        }
    }

    const auto apply = [&](const rocks::Vec3d& value, double w) noexcept {
        return rocks::Vec3d(
            value.x * blend[0][0] + value.y * blend[0][1] + value.z * blend[0][2] + w * blend[0][3],
            value.x * blend[1][0] + value.y * blend[1][1] + value.z * blend[1][2] + w * blend[1][3],
            value.x * blend[2][0] + value.y * blend[2][1] + value.z * blend[2][2] +
                w * blend[2][3]);
    };
    position = apply(vertex.position, 1.0);
    const rocks::Vec3d n = apply(vertex.normal, 0.0);
    const rocks::Vec3d t = apply(vertex.tangent, 0.0);
    normal = n * (1.0 / n.Length());
    tangent = t * (1.0 / t.Length());
}

void CheckSkinnedScene(const char* label, const SkinnedSceneReadback& gpu,
                       const SkinnedSceneReadback& cpu, const SkinnedSceneReadback& bind,
                       SkinnedSceneCheck check) noexcept {
    const bool ready = gpu.present && cpu.present && bind.present;
    check(ready, "scene W runs read back");
    if (!ready) {
        return;
    }

    const rocks::usize pixels = static_cast<rocks::usize>(gpu.size.x) * gpu.size.y;
    const char* const names[2] = {"Forward+", "Deferred"};
    for (rocks::uint32 path = 0; path < 2; ++path) {
        const bool deferred = path == 1;
        const rocks::Array<rocks::uint8>& gpuDepth =
            deferred ? gpu.deferredDepth : gpu.forwardDepth;
        const rocks::Array<rocks::uint8>& cpuDepth =
            deferred ? cpu.deferredDepth : cpu.forwardDepth;
        const rocks::Array<rocks::uint8>& bindDepth =
            deferred ? bind.deferredDepth : bind.forwardDepth;
        const rocks::Array<rocks::uint8>& gpuColor =
            deferred ? gpu.deferredColor : gpu.forwardColor;
        const rocks::Array<rocks::uint8>& cpuColor =
            deferred ? cpu.deferredColor : cpu.forwardColor;
        rocks::uint32 covered = 0;
        rocks::uint32 moved = 0;
        rocks::uint32 depthMismatch = 0;
        rocks::uint32 colorMismatch = 0;
        rocks::uint32 normalMismatch = 0;
        double largestColor = 0.0;
        for (rocks::usize pixel = 0; pixel < pixels; ++pixel) {
            const double expectedDepth = FloatAt(cpuDepth, pixel);
            const double gotDepth = FloatAt(gpuDepth, pixel);
            covered += expectedDepth > 0.0 ? 1u : 0u;
            moved += rocks::math::Abs(gotDepth - FloatAt(bindDepth, pixel)) > SkinnedSceneMovedDepth
                         ? 1u
                         : 0u;
            depthMismatch +=
                rocks::math::Abs(gotDepth - expectedDepth) > SkinnedSceneDepthTolerance ? 1u : 0u;
            bool colorSame = true;
            for (int channel = 0; channel < 3; ++channel) {
                const double expected = HalfAt(cpuColor, pixel * 4 + channel);
                const double error =
                    rocks::math::Abs(HalfAt(gpuColor, pixel * 4 + channel) - expected);
                largestColor = rocks::math::Max(largestColor, error);
                colorSame = colorSame &&
                            error <= SkinnedSceneColorAbsolute +
                                         SkinnedSceneColorRelative * rocks::math::Abs(expected);
            }

            colorMismatch += colorSame ? 0u : 1u;
            if (deferred) {
                bool normalSame = true;
                for (rocks::uint32 channel = 0; channel < 3; ++channel) {
                    const rocks::uint32 a = TenBitAt(gpu.gbufferA, pixel, channel);
                    const rocks::uint32 b = TenBitAt(cpu.gbufferA, pixel, channel);
                    normalSame = normalSame && (a > b ? a - b : b - a) <= SkinnedSceneNormalSteps;
                }

                normalMismatch += normalSame ? 0u : 1u;
            }
        }

        const rocks::uint32 limit =
            static_cast<rocks::uint32>(covered * SkinnedSceneMismatchFraction);
        printf("    scene W %s %s: covered %u, moved %u, depth mismatches %u, color mismatches %u "
               "(largest %.4f), normal mismatches %u\n",
               label, names[path], covered, moved, depthMismatch, colorMismatch, largestColor,
               normalMismatch);
        check(covered >= SkinnedSceneMinCovered && moved >= SkinnedSceneMinMoved,
              "scene W covers the skinned column and its bones move it");
        check(depthMismatch <= limit && colorMismatch <= limit && normalMismatch <= limit,
              "scene W GPU skinning matches the CPU skinned mesh");
    }
}

} // namespace sandbox
