#include "MaterialSceneSkinned.h"

#include "RaySurfaceComparison.h"

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector4.h>
#include <Renderer/RendererGpu.h>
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
// 광선 법선 화면(0–1)의 허용과, 다른 자세와 달라야 하는 픽셀의 하한이다.
constexpr double SkinnedSceneRayTolerance = 0.02;
constexpr rocks::uint32 SkinnedSceneMinRayMoved = 100;
// GPU run은 기둥과 WPO 평면의 BLAS를 프레임마다 갱신한다.
constexpr rocks::uint32 SkinnedSceneRayUpdates = 2;
constexpr rocks::uint32 SkinnedSceneTenBitMax = 1023;
constexpr rocks::uint32 SkinnedSceneTenBits = 10;
// velocity 비교 허용 오차(viewport UV — 렌더러 self-test 장면 C와 같다)와 움직인 기둥 픽셀
// 하한이다.
constexpr double SkinnedSceneVelocityTolerance = 1.0e-3;
constexpr rocks::uint32 SkinnedSceneMinVelocityPixels = 300;
// 광선·삼각형 교차의 평행 판정 문턱이다.
constexpr double SkinnedSceneRayParallel = 1.0e-12;
// morph 자료(38.5c절 RS12c): A는 가운데 고리(z 60) 정점을 축에서 바깥으로 10 cm 부풀리고 법선을 z로
// −0.4 기울인다, B는 윗면(z 120) 정점을 y로 14 cm 옮긴다.
constexpr double SkinnedSceneMorphRingZ = 60.0;
constexpr double SkinnedSceneMorphBulge = 10.0;
constexpr double SkinnedSceneMorphNormalTilt = -0.4;
constexpr double SkinnedSceneMorphTopShiftY = 14.0;
constexpr double SkinnedSceneMorphMatch = 1.0e-6;
constexpr rocks::uint32 SkinnedSceneHalfBits = 16;
constexpr rocks::uint32 SkinnedSceneHalfMask = 0xFFFFu;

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

// translated world 점의 viewport UV다(y 아래 방향, w 아래 한계 — VelocityEncoding.rsh와 같은 식).
rocks::Vec2d ViewportUv(const rocks::Mat4d& translatedWorldToClip,
                        const rocks::Vec3d& point) noexcept {
    const rocks::Vec4d clip =
        translatedWorldToClip.TransformVector4(rocks::Vec4d(point.x, point.y, point.z, 1.0));
    const double w =
        rocks::math::Max(clip.w, static_cast<double>(rocks::render::RendererVelocityMinClipW));
    return rocks::Vec2d(clip.x / w * 0.5 + 0.5, clip.y / w * -0.5 + 0.5);
}

// 광선·삼각형 교차(Moller-Trumbore, 양면)다. 맞으면 t > 0과 무게중심 (1 - u - v, u, v)를 준다.
bool IntersectTriangle(const rocks::Vec3d& origin, const rocks::Vec3d& direction,
                       const rocks::Vec3d& v0, const rocks::Vec3d& v1, const rocks::Vec3d& v2,
                       double& t, double& u, double& v) noexcept {
    const rocks::Vec3d e1 = v1 - v0;
    const rocks::Vec3d e2 = v2 - v0;
    const rocks::Vec3d p = Cross(direction, e2);
    const double det = Dot(e1, p);
    if (rocks::math::Abs(det) < SkinnedSceneRayParallel) {
        return false;
    }

    const double inverse = 1.0 / det;
    const rocks::Vec3d s = origin - v0;
    u = Dot(s, p) * inverse;
    if (u < 0.0 || u > 1.0) {
        return false;
    }

    const rocks::Vec3d q = Cross(s, e1);
    v = Dot(direction, q) * inverse;
    if (v < 0.0 || u + v > 1.0) {
        return false;
    }

    t = Dot(e2, q) * inverse;
    return t > 0.0;
}

// half 둘을 한 word로(아래 16 bit가 첫째)다.
rocks::uint32 PackHalf2(double first, double second) noexcept {
    const rocks::uint32 low = rocks::Float16::FromFloat(static_cast<float>(first)).bits;
    const rocks::uint32 high = rocks::Float16::FromFloat(static_cast<float>(second)).bits;
    return low | (high << SkinnedSceneHalfBits);
}

double UnpackHalf(rocks::uint32 word, rocks::uint32 which) noexcept {
    const rocks::uint16 bits =
        static_cast<rocks::uint16>((word >> (which * SkinnedSceneHalfBits)) & SkinnedSceneHalfMask);
    return rocks::Float16::FromBits(bits).ToFloat();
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

bool BuildSkinnedSceneMorphs(const SkinnedSceneGeometry& geometry,
                             SkinnedSceneMorphData& out) noexcept {
    out.offsets.Clear();
    out.entries.Clear();
    if (!out.offsets.TryEnsureCapacity(geometry.vertices.Size() + 1)) {
        return false;
    }

    for (const SkinnedSceneVertex& vertex : geometry.vertices) {
        (void)out.offsets.TryPushBack(static_cast<rocks::uint32>(out.entries.Size()));
        const rocks::Vec3d& p = vertex.position;
        if (rocks::math::Abs(p.z - SkinnedSceneMorphRingZ) < SkinnedSceneMorphMatch) {
            const double radius = rocks::math::Sqrt(p.x * p.x + p.y * p.y);
            SkinnedSceneMorphEntry entry;
            entry.words[0] = 0;
            entry.words[1] = PackHalf2(p.x / radius * SkinnedSceneMorphBulge,
                                       p.y / radius * SkinnedSceneMorphBulge);
            entry.words[2] = PackHalf2(0.0, 0.0);
            entry.words[3] = PackHalf2(0.0, SkinnedSceneMorphNormalTilt);
            if (!out.entries.TryPushBack(entry)) {
                return false;
            }
        }

        if (rocks::math::Abs(p.z - SkinnedSceneHeight) < SkinnedSceneMorphMatch) {
            SkinnedSceneMorphEntry entry;
            entry.words[0] = 1;
            entry.words[1] = PackHalf2(0.0, SkinnedSceneMorphTopShiftY);
            entry.words[2] = PackHalf2(0.0, 0.0);
            entry.words[3] = PackHalf2(0.0, 0.0);
            if (!out.entries.TryPushBack(entry)) {
                return false;
            }
        }
    }

    (void)out.offsets.TryPushBack(static_cast<rocks::uint32>(out.entries.Size()));
    return true;
}

SkinnedSceneVertex
MorphSkinnedSceneVertex(const SkinnedSceneVertex& vertex, const SkinnedSceneMorphData& morphs,
                        rocks::usize index,
                        const float (&weights)[SkinnedSceneMorphCount]) noexcept {
    SkinnedSceneVertex result = vertex;
    rocks::Vec3d deltaPosition;
    rocks::Vec3d deltaNormal;
    for (rocks::uint32 entry = morphs.offsets[index]; entry < morphs.offsets[index + 1]; ++entry) {
        const SkinnedSceneMorphEntry& item = morphs.entries[entry];
        const double weight = weights[item.words[0]];
        deltaPosition += rocks::Vec3d(UnpackHalf(item.words[1], 0), UnpackHalf(item.words[1], 1),
                                      UnpackHalf(item.words[2], 0)) *
                         weight;
        deltaNormal += rocks::Vec3d(UnpackHalf(item.words[2], 1), UnpackHalf(item.words[3], 0),
                                    UnpackHalf(item.words[3], 1)) *
                       weight;
    }

    result.position = vertex.position + deltaPosition;
    const rocks::Vec3d n = vertex.normal + deltaNormal;
    result.normal = n * (1.0 / n.Length());
    const rocks::Vec3d t = vertex.tangent - result.normal * Dot(vertex.tangent, result.normal);
    result.tangent = t * (1.0 / t.Length());
    return result;
}

void SkinnedScenePose(double fraction,
                      rocks::render::RenderSkinBone (&bones)[SkinnedSceneBones]) noexcept {
    const SkinnedAffine bone1 =
        AffineRotateX(SkinnedSceneAngle1Degrees * fraction, SkinnedScenePivot1);
    SkinnedAffine local2 = AffineRotateX(SkinnedSceneAngle2Degrees * fraction, SkinnedScenePivot2);
    local2.m[3][1] += SkinnedSceneBone2ShiftY * fraction;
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

namespace {

// 광선이 본 기둥과 WPO 평면을 CPU run과 견준다(Docs/Design/RayScene 6장 RT5a). GPU run의 BLAS는
// 머티리얼 셰이더가 쓴 정점이고 CPU run의 BLAS는 옮겨 둔 정적 메시다. bind는 기둥의 모양이 다른
// run이다. 광선을 쏘지 못하는 장치면 모두 비어 있다.
void CheckSkinnedRays(const char* label, const SkinnedSceneReadback& gpu,
                      const SkinnedSceneReadback& cpu, const SkinnedSceneReadback& bind,
                      SkinnedSceneCheck check) noexcept {
    if (gpu.rays.IsEmpty() && cpu.rays.IsEmpty() && bind.rays.IsEmpty()) {
        return;
    }

    const rocks::usize pixels = static_cast<rocks::usize>(gpu.size.x) * gpu.size.y;
    const rocks::usize bytes = pixels * 8;
    const bool ready =
        gpu.rays.Size() == bytes && cpu.rays.Size() == bytes && bind.rays.Size() == bytes;
    check(ready, "scene W ray images read back");
    if (!ready) {
        return;
    }

    const auto differs = [](const SkinnedSceneReadback& a, const SkinnedSceneReadback& b,
                            rocks::usize pixel) noexcept {
        bool different = false;
        for (int channel = 0; channel < 3; ++channel) {
            different = different || rocks::math::Abs(HalfAt(a.rays, pixel * 4 + channel) -
                                                      HalfAt(b.rays, pixel * 4 + channel)) >
                                         SkinnedSceneRayTolerance;
        }

        return different;
    };
    rocks::uint32 covered = 0;
    rocks::uint32 moved = 0;
    rocks::uint32 mismatch = 0;
    for (rocks::usize pixel = 0; pixel < pixels; ++pixel) {
        bool hit = false;
        for (int channel = 0; channel < 3; ++channel) {
            hit = hit || HalfAt(cpu.rays, pixel * 4 + channel) > SkinnedSceneRayTolerance;
        }

        covered += hit ? 1u : 0u;
        moved += differs(gpu, bind, pixel) ? 1u : 0u;
        mismatch += differs(gpu, cpu, pixel) ? 1u : 0u;
    }

    printf("    scene W %s rays: covered %u, moved %u, mismatches %u, updated geometries %u "
           "(CPU %u)\n",
           label, covered, moved, mismatch, gpu.updatedGeometries, cpu.updatedGeometries);
    check(covered >= SkinnedSceneMinCovered && moved >= SkinnedSceneMinRayMoved,
          "scene W rays see the deformed column");
    check(mismatch <= static_cast<rocks::uint32>(covered * SkinnedSceneMismatchFraction),
          "scene W rays see the same surfaces as the CPU deformed meshes");
    check(gpu.updatedGeometries == SkinnedSceneRayUpdates && cpu.updatedGeometries == 0,
          "scene W updates one ray geometry per deforming instance");
    if (!gpu.raySurface.IsEmpty()) {
        // 히트의 표면은 스키닝한 정점의 셰이딩 법선이라 같은 run의 GBuffer와 같다.
        RaySurfaceImages images;
        images.width = gpu.size.x;
        images.height = gpu.size.y;
        images.gbufferA = gpu.gbufferA.View();
        images.rays = gpu.raySurface.View();
        const RaySurfaceDifference difference = CompareRaySurface(images, RaySurfaceKind::Normal);
        check(ReportRaySurface(label, images, difference, SkinnedSceneMinCovered),
              "scene W ray hits find the shading normal of the raster");
    }
}

} // namespace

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

    CheckSkinnedRays(label, gpu, cpu, bind, check);
}

void CheckSkinnedTranslucent(const char* label, const SkinnedSceneReadback& gpu,
                             const SkinnedSceneReadback& cpu, const SkinnedSceneReadback& opaque,
                             SkinnedSceneCheck check) noexcept {
    const bool ready = gpu.present && cpu.present && opaque.present;
    check(ready, "scene W translucent runs read back");
    if (!ready) {
        return;
    }

    const rocks::usize pixels = static_cast<rocks::usize>(gpu.size.x) * gpu.size.y;
    const char* const names[2] = {"Forward+", "Deferred"};
    for (rocks::uint32 path = 0; path < 2; ++path) {
        const bool deferred = path == 1;
        const rocks::Array<rocks::uint8>& gpuColor =
            deferred ? gpu.deferredColor : gpu.forwardColor;
        const rocks::Array<rocks::uint8>& cpuColor =
            deferred ? cpu.deferredColor : cpu.forwardColor;
        const rocks::Array<rocks::uint8>& opaqueColor =
            deferred ? opaque.deferredColor : opaque.forwardColor;
        rocks::uint32 mismatches = 0;
        rocks::uint32 tinted = 0;
        double largest = 0.0;
        const auto near = [](double value, double expected) noexcept {
            return rocks::math::Abs(value - expected) <=
                   SkinnedSceneColorAbsolute +
                       SkinnedSceneColorRelative * rocks::math::Abs(expected);
        };
        for (rocks::usize pixel = 0; pixel < pixels; ++pixel) {
            bool same = true;
            bool sameAsOpaque = true;
            for (int channel = 0; channel < 3; ++channel) {
                const double got = HalfAt(gpuColor, pixel * 4 + channel);
                const double expected = HalfAt(cpuColor, pixel * 4 + channel);
                largest = rocks::math::Max(largest, rocks::math::Abs(got - expected));
                same = same && near(got, expected);
                sameAsOpaque = sameAsOpaque && near(got, HalfAt(opaqueColor, pixel * 4 + channel));
            }

            mismatches += same ? 0u : 1u;
            tinted += sameAsOpaque ? 0u : 1u;
        }

        printf("    scene W %s %s: tinted %u, color mismatches %u (largest %.4f)\n", label,
               names[path], tinted, mismatches, largest);
        check(tinted >= SkinnedSceneMinMoved, "scene W draws the translucent skinned column");
        check(mismatches <= static_cast<rocks::uint32>(tinted * SkinnedSceneMismatchFraction),
              "scene W translucent GPU skinning matches the CPU skinned mesh");
    }
}

void CheckSkinnedVelocity(const char* label, const SkinnedSceneReadback& run,
                          rocks::uint32 influences, double frontSign,
                          const rocks::Vec3d& columnOrigin, bool moving, bool morph,
                          rocks::Allocator& allocator, SkinnedSceneCheck check) noexcept {
    check(run.present, "scene W velocity run reads back");
    if (!run.present) {
        return;
    }

    SkinnedSceneGeometry geometry(allocator);
    rocks::Array<rocks::Vec3d> current(allocator);
    rocks::Array<rocks::Vec3d> previous(allocator);
    SkinnedSceneMorphData morphs(allocator);
    const bool built = BuildSkinnedSceneGeometry(influences, frontSign, geometry) &&
                       BuildSkinnedSceneMorphs(geometry, morphs) &&
                       current.TryResize(geometry.vertices.Size()) &&
                       previous.TryResize(geometry.vertices.Size());
    check(built, "scene W velocity reference allocates");
    if (!built) {
        return;
    }

    rocks::render::RenderSkinBone pose[SkinnedSceneBones];
    rocks::render::RenderSkinBone before[SkinnedSceneBones];
    SkinnedScenePose(1.0, pose);
    SkinnedScenePose(SkinnedScenePreviousFraction, before);
    for (rocks::usize index = 0; index < geometry.vertices.Size(); ++index) {
        rocks::Vec3d normal;
        rocks::Vec3d tangent;
        const SkinnedSceneVertex now =
            morph ? MorphSkinnedSceneVertex(geometry.vertices[index], morphs, index,
                                            SkinnedSceneMorphWeights)
                  : geometry.vertices[index];
        const SkinnedSceneVertex then =
            morph ? MorphSkinnedSceneVertex(geometry.vertices[index], morphs, index,
                                            SkinnedScenePreviousMorphWeights)
                  : geometry.vertices[index];
        SkinSkinnedSceneVertex(now, pose, current[index], normal, tangent);
        SkinSkinnedSceneVertex(then, before, previous[index], normal, tangent);
    }

    CheckColumnVelocity(label, run, geometry.indices.View(), current.View(), previous.View(),
                        columnOrigin, moving, allocator, check);
}

void CheckColumnVelocity(const char* label, const SkinnedSceneReadback& run,
                         rocks::Span<const rocks::uint16> indices,
                         rocks::Span<const rocks::Vec3d> current,
                         rocks::Span<const rocks::Vec3d> previous, const rocks::Vec3d& columnOrigin,
                         bool moving, rocks::Allocator& allocator,
                         SkinnedSceneCheck check) noexcept {
    rocks::Array<rocks::uint8> column(allocator);
    const rocks::usize pixels = static_cast<rocks::usize>(run.size.x) * run.size.y;
    if (!column.TryResize(pixels)) {
        check(false, "scene W velocity reference allocates");
        return;
    }

    const char* const names[2] = {"Forward+", "Deferred"};
    const double limit = rocks::render::RendererVelocityMaxMagnitude;
    const double marker = rocks::render::RendererVelocityNotWrittenMarker;
    for (rocks::uint32 path = 0; path < 2; ++path) {
        const rocks::render::RenderView& view = path == 0 ? run.forwardView : run.deferredView;
        const rocks::Array<rocks::uint8>& velocity =
            path == 0 ? run.forwardVelocity : run.deferredVelocity;
        // 기둥 local로 옮긴 카메라 상대 원점이다(translated world + 카메라 − 기둥 위치).
        const rocks::Vec3d toLocal = view.cameraLocation - columnOrigin;
        rocks::uint32 columnPixels = 0;
        rocks::uint32 compared = 0;
        rocks::uint32 mismatches = 0;
        double largest = 0.0;
        // 기둥 맞음 여부와 그 픽셀의 기대 velocity다(첫 걸음에 모두 구한다).
        rocks::Array<rocks::Vec2d> expected(allocator);
        if (!expected.TryResize(pixels)) {
            check(false, "scene W velocity reference allocates");
            return;
        }

        for (rocks::int32 y = 0; y < run.size.y; ++y) {
            for (rocks::int32 x = 0; x < run.size.x; ++x) {
                const rocks::usize pixel = static_cast<rocks::usize>(y) * run.size.x + x;
                const double ndcX = (x + 0.5) / view.renderSize.x * 2.0 - 1.0;
                const double ndcY = 1.0 - (y + 0.5) / view.renderSize.y * 2.0;
                const rocks::Vec4d nearClip =
                    view.clipToView.TransformVector4(rocks::Vec4d(ndcX, ndcY, 1.0, 1.0));
                const rocks::Vec4d midClip =
                    view.clipToView.TransformVector4(rocks::Vec4d(ndcX, ndcY, 0.5, 1.0));
                const rocks::Vec3d nearView(nearClip.x / nearClip.w, nearClip.y / nearClip.w,
                                            nearClip.z / nearClip.w);
                const rocks::Vec3d midView(midClip.x / midClip.w, midClip.y / midClip.w,
                                           midClip.z / midClip.w);
                const rocks::Vec3d origin = view.viewToTranslatedWorld.TransformPoint(nearView);
                const rocks::Vec3d direction =
                    view.viewToTranslatedWorld.TransformVector(midView - nearView);
                const rocks::Vec3d localOrigin = origin + toLocal;
                double bestT = 1.0e300;
                double bestU = 0.0;
                double bestV = 0.0;
                rocks::usize bestTriangle = indices.Size();
                for (rocks::usize index = 0; index + 2 < indices.Size(); index += 3) {
                    double hitT = 0.0;
                    double hitU = 0.0;
                    double hitV = 0.0;
                    if (IntersectTriangle(localOrigin, direction, current[indices[index]],
                                          current[indices[index + 1]], current[indices[index + 2]],
                                          hitT, hitU, hitV) &&
                        hitT < bestT) {
                        bestT = hitT;
                        bestU = hitU;
                        bestV = hitV;
                        bestTriangle = index;
                    }
                }

                column[pixel] = bestTriangle < indices.Size() ? 1u : 0u;
                expected[pixel] = rocks::Vec2d(marker, 0.0);
                if (column[pixel] == 0 || !moving) {
                    continue;
                }

                const double w0 = 1.0 - bestU - bestV;
                const rocks::Vec3d beforeLocal = previous[indices[bestTriangle]] * w0 +
                                                 previous[indices[bestTriangle + 1]] * bestU +
                                                 previous[indices[bestTriangle + 2]] * bestV;
                const rocks::Vec3d hit = origin + direction * bestT;
                const rocks::Vec2d delta =
                    ViewportUv(view.translatedWorldToClip, beforeLocal - toLocal) -
                    ViewportUv(view.translatedWorldToClip, hit);
                expected[pixel] = rocks::Vec2d(rocks::math::Clamp(delta.x, -limit, limit),
                                               rocks::math::Clamp(delta.y, -limit, limit));
            }
        }

        for (rocks::int32 y = 1; y + 1 < run.size.y; ++y) {
            for (rocks::int32 x = 1; x + 1 < run.size.x; ++x) {
                const rocks::usize pixel = static_cast<rocks::usize>(y) * run.size.x + x;
                bool interior = true;
                for (rocks::int32 dy = -1; dy <= 1; ++dy) {
                    for (rocks::int32 dx = -1; dx <= 1; ++dx) {
                        interior =
                            interior &&
                            column[static_cast<rocks::usize>(y + dy) * run.size.x + x + dx] ==
                                column[pixel];
                    }
                }

                if (!interior) {
                    continue;
                }

                ++compared;
                columnPixels += column[pixel];
                const double gx = HalfAt(velocity, pixel * 2);
                const double gy = HalfAt(velocity, pixel * 2 + 1);
                const rocks::Vec2d want = expected[pixel];
                bool same = false;
                if (want.x == marker) {
                    same = gx == marker && gy == 0.0;
                } else {
                    const double error = rocks::math::Max(rocks::math::Abs(gx - want.x),
                                                          rocks::math::Abs(gy - want.y));
                    largest = rocks::math::Max(largest, error);
                    same = error <= SkinnedSceneVelocityTolerance;
                }

                if (!same) {
                    if (mismatches < 4) {
                        printf("    scene W %s %s (%d, %d): velocity (%.6f, %.6f), expected "
                               "(%.6f, %.6f)\n",
                               label, names[path], x, y, gx, gy, want.x, want.y);
                    }

                    ++mismatches;
                }
            }
        }

        printf("    scene W %s %s velocity: compared %u, column %u, mismatches %u (largest %.6f)\n",
               label, names[path], compared, columnPixels, mismatches, largest);
        check(columnPixels >= SkinnedSceneMinVelocityPixels,
              "scene W velocity run covers the skinned column");
        check(mismatches <= static_cast<rocks::uint32>(columnPixels * SkinnedSceneMismatchFraction),
              moving ? "scene W column velocity matches the CPU previous-position projection"
                     : "scene W column velocity is not written when the column does not move");
    }
}

} // namespace sandbox
