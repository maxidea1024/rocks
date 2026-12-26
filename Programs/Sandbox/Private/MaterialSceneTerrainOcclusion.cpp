#include "MaterialSceneTerrainOcclusion.h"

#include "MaterialSceneTerrainContent.h"

#include <Core/Math/Float16.h>
#include <RendererShaders/RendererShaderTypes.h>

#include <stdio.h>
#include <string.h>

// 장면 TO(지형 HZB 가림과 holdout — Docs/Design/Renderer 45.2.12절 TNR1d1) 배치와 대조다.
namespace sandbox {

namespace {

using rocks::render::TerrainDrawPhase;
using rocks::render::TerrainDrawRecord;
using OcclusionRun = TerrainOcclusionSceneReadback;

// 카메라는 (100, 0, 0)에서 +X를 보고 시야각이 90도다. 언덕의 화면 사각형을 벽과 산마루가 HZB
// 판정 texel 하나(화면 비 약 0.13)보다 넉넉히 덮게 놓는다.
const rocks::Vec3d TerrainOcclusionWallCenter(500.0, -220.0, 0.0);
const rocks::Vec3d TerrainOcclusionWallHalf(5.0, 200.0, 200.0);
// component 원점(칸 (0, 0) 꼭짓점의 높이 0)이다. 언덕 component의 한 변은 700 cm다.
const rocks::Vec3d TerrainOcclusionBehindWallOrigin(1800.0, -1350.0, -100.0);
const rocks::Vec3d TerrainOcclusionBehindMountainOrigin(1800.0, 650.0, -100.0);
const rocks::Vec3d TerrainOcclusionMountainOrigin(300.0, 0.0, -300.0);

constexpr rocks::usize TerrainOcclusionDepthBytes = sizeof(float);
constexpr rocks::usize TerrainOcclusionColorBytes = 4 * sizeof(rocks::uint16);
// 간접 인자 하나에서 instance 수의 자리(uint32)다.
constexpr rocks::usize TerrainOcclusionInstanceWord = 1;
// holdout을 확인하는 지형 안쪽 픽셀 하한이다(산이 256² 화면의 오른쪽 아래를 덮는다).
constexpr rocks::uint32 TerrainOcclusionMinHoldoutPixels = 4096;
constexpr rocks::usize TerrainOcclusionMessageBytes = 192;
constexpr rocks::uint32 TerrainOcclusionPrinted = 4;

const char* const TerrainOcclusionViewNames[TerrainOcclusionSceneViewCount] = {"Forward+",
                                                                               "Deferred"};

const OcclusionRun& RunOf(const rocks::Array<OcclusionRun>& runs,
                          TerrainOcclusionSceneMode mode) noexcept {
    return runs[static_cast<rocks::usize>(mode)];
}

bool SameBytes(const rocks::Array<rocks::uint8>& a, const rocks::Array<rocks::uint8>& b) noexcept {
    return !a.IsEmpty() && a.Size() == b.Size() && memcmp(a.Data(), b.Data(), a.Size()) == 0;
}

// 간접으로 그린 단계의 번호다(직접 그리기면 TerrainOcclusionScenePhases).
rocks::uint32 PhaseOf(const TerrainDrawRecord& draw) noexcept {
    switch (draw.phase) {
    case TerrainDrawPhase::DepthFirst:
        return TerrainOcclusionSceneDepthFirst;
    case TerrainDrawPhase::DepthSecond:
        return TerrainOcclusionSceneDepthSecond;
    case TerrainDrawPhase::Final:
        return TerrainOcclusionSceneFinal;
    case TerrainDrawPhase::Direct:
        break;
    }

    return TerrainOcclusionScenePhases;
}

// 세 단계의 instance 수가 기대와 같은가다. 다르면 값을 출력한다.
bool PhasesAre(const OcclusionRun::View& view, rocks::uint32 component, rocks::uint32 first,
               rocks::uint32 second, rocks::uint32 last) noexcept {
    const rocks::uint32 values[TerrainOcclusionScenePhases] = {
        view.instances[TerrainOcclusionSceneDepthFirst][component],
        view.instances[TerrainOcclusionSceneDepthSecond][component],
        view.instances[TerrainOcclusionSceneFinal][component]};
    const bool same = values[0] == first && values[1] == second && values[2] == last;
    if (!same) {
        printf("    scene TO component %u phases are %d %d %d, expected %d %d %d\n", component,
               static_cast<int>(values[0]), static_cast<int>(values[1]),
               static_cast<int>(values[2]), static_cast<int>(first), static_cast<int>(second),
               static_cast<int>(last));
    }

    return same;
}

void CheckOccludedRun(const OcclusionRun& run, TerrainOcclusionSceneCheck check) noexcept {
    for (rocks::uint32 index = 0; index < run.frames.Size(); ++index) {
        for (rocks::uint32 view = 0; view < TerrainOcclusionSceneViewCount; ++view) {
            const OcclusionRun::View& result = run.frames[index].views[view];
            const char* name = TerrainOcclusionViewNames[view];
            const bool removed = index >= TerrainOcclusionSceneRemoveFrame;
            char message[TerrainOcclusionMessageBytes];
            snprintf(message, sizeof(message),
                     "scene TO %s frame %u runs HZB occlusion exactly after the first frame", name,
                     index + 1);
            check(result.occlusion == (index > 0), message);
            bool expected = true;
            const char* what = "draws every terrain component in the first phase";
            if (index == 0) {
                for (rocks::uint32 component = 0; component < TerrainOcclusionSceneComponents;
                     ++component) {
                    expected =
                        PhasesAre(result, component, 1, TerrainOcclusionSceneNoDraw, 1) && expected;
                }
            } else {
                // 가려진 동안 0·0·0, 치운 프레임 0·1·1, 그 뒤 1·0·1이다.
                const bool recovered = index == TerrainOcclusionSceneRemoveFrame;
                const rocks::uint32 first = removed && !recovered ? 1u : 0u;
                const rocks::uint32 second = recovered ? 1u : 0u;
                const rocks::uint32 last = removed ? 1u : 0u;
                what = recovered ? "draws the uncovered terrain in the second phase"
                       : removed ? "draws the uncovered terrain in the first phase"
                                 : "draws no instance of the terrain behind the wall and mountain";
                expected =
                    PhasesAre(result, TerrainOcclusionSceneBehindWall, first, second, last) &&
                    PhasesAre(result, TerrainOcclusionSceneBehindMountain, first, second, last);
                if (!removed) {
                    expected =
                        PhasesAre(result, TerrainOcclusionSceneMountain, 1, 0, 1) && expected;
                }
            }

            snprintf(message, sizeof(message), "scene TO %s frame %u %s", name, index + 1, what);
            check(expected, message);
        }
    }
}

void CheckUnoccludedRun(const OcclusionRun& run, TerrainOcclusionSceneCheck check) noexcept {
    bool expected = true;
    for (rocks::uint32 index = 0; index < run.frames.Size(); ++index) {
        const rocks::uint32 components = index >= TerrainOcclusionSceneRemoveFrame
                                             ? TerrainOcclusionSceneMountain
                                             : TerrainOcclusionSceneComponents;
        for (const OcclusionRun::View& view : run.frames[index].views) {
            expected = expected && !view.occlusion;
            for (rocks::uint32 component = 0; component < components; ++component) {
                expected =
                    PhasesAre(view, component, 1, TerrainOcclusionSceneNoDraw, 1) && expected;
            }
        }
    }

    check(expected, "scene TO without occlusion draws every terrain component in one phase");
}

void CheckSamePictures(const OcclusionRun& on, const OcclusionRun& off,
                       TerrainOcclusionSceneCheck check) noexcept {
    for (rocks::uint32 index = 0; index < on.frames.Size(); ++index) {
        for (rocks::uint32 view = 0; view < TerrainOcclusionSceneViewCount; ++view) {
            const OcclusionRun::View& a = on.frames[index].views[view];
            const OcclusionRun::View& b = off.frames[index].views[view];
            char message[TerrainOcclusionMessageBytes];
            snprintf(message, sizeof(message),
                     "scene TO %s frame %u depth and color are bit identical without occlusion",
                     TerrainOcclusionViewNames[view], index + 1);
            check(SameBytes(a.depth, b.depth) && SameBytes(a.color, b.color), message);
        }
    }
}

// 지형이 덮는 픽셀인가다(지형 없는 장면과 깊이가 다르다).
bool CoversTerrain(const OcclusionRun::View& with, const OcclusionRun::View& without,
                   rocks::usize pixel) noexcept {
    const rocks::usize at = pixel * TerrainOcclusionDepthBytes;
    return memcmp(with.depth.Data() + at, without.depth.Data() + at, TerrainOcclusionDepthBytes) !=
           0;
}

void CheckHoldoutPixels(const char* name, const OcclusionRun::View& empty,
                        const OcclusionRun::View& base, const OcclusionRun::View& holdout,
                        rocks::IntVec2 size, TerrainOcclusionSceneCheck check) noexcept {
    const rocks::usize pixels = static_cast<rocks::usize>(size.x) * size.y;
    if (empty.depth.Size() != pixels * TerrainOcclusionDepthBytes ||
        base.depth.Size() != empty.depth.Size() ||
        base.color.Size() != pixels * TerrainOcclusionColorBytes ||
        holdout.color.Size() != base.color.Size()) {
        check(false, "scene TO holdout runs read back every picture");
        return;
    }

    const rocks::uint16 expected[4] = {0, 0, 0, rocks::Float16::FromFloat(1.0f).bits};
    rocks::uint32 inside = 0;
    rocks::uint32 wrongInside = 0;
    rocks::uint32 wrongOutside = 0;
    for (rocks::int32 y = 1; y + 1 < size.y; ++y) {
        for (rocks::int32 x = 1; x + 1 < size.x; ++x) {
            // 이웃까지 모두 지형이거나 모두 지형이 아닌 픽셀만 본다(경계 1 픽셀을 뺀다).
            rocks::uint32 covered = 0;
            for (rocks::int32 dy = -1; dy <= 1; ++dy) {
                for (rocks::int32 dx = -1; dx <= 1; ++dx) {
                    const rocks::usize near = static_cast<rocks::usize>(y + dy) * size.x + (x + dx);
                    covered += CoversTerrain(base, empty, near) ? 1u : 0u;
                }
            }

            const rocks::usize pixel = static_cast<rocks::usize>(y) * size.x + x;
            const rocks::uint8* color = holdout.color.Data() + pixel * TerrainOcclusionColorBytes;
            bool wrong = false;
            if (covered == 9) {
                ++inside;
                wrong = memcmp(color, expected, sizeof(expected)) != 0;
                wrongInside += wrong ? 1u : 0u;
            } else if (covered == 0) {
                wrong = memcmp(color, base.color.Data() + pixel * TerrainOcclusionColorBytes,
                               TerrainOcclusionColorBytes) != 0;
                wrongOutside += wrong ? 1u : 0u;
            }

            if (wrong && wrongInside + wrongOutside <= TerrainOcclusionPrinted) {
                printf("    scene TO %s holdout differs %s the terrain at (%d, %d)\n", name,
                       covered == 0 ? "outside" : "inside", x, y);
            }
        }
    }

    printf("    scene TO %s holdout terrain covers %u pixels\n", name, inside);
    char message[TerrainOcclusionMessageBytes];
    snprintf(message, sizeof(message),
             "scene TO %s holdout terrain pixels are exactly (0, 0, 0, 1)", name);
    check(inside >= TerrainOcclusionMinHoldoutPixels && wrongInside == 0, message);
    snprintf(message, sizeof(message),
             "scene TO %s holdout terrain leaves every other pixel unchanged", name);
    check(wrongOutside == 0, message);
}

} // namespace

TerrainOcclusionSceneOptions
TerrainOcclusionSceneOptionsOf(TerrainOcclusionSceneMode mode) noexcept {
    TerrainOcclusionSceneOptions options;
    switch (mode) {
    case TerrainOcclusionSceneMode::Occlusion:
        options.frames = TerrainOcclusionSceneFrames;
        break;
    case TerrainOcclusionSceneMode::NoOcclusion:
        options.occlusion = false;
        options.frames = TerrainOcclusionSceneFrames;
        break;
    case TerrainOcclusionSceneMode::NoTerrain:
        options.support = true;
        options.propagate = true;
        options.terrain = false;
        break;
    case TerrainOcclusionSceneMode::HoldoutBase:
        options.support = true;
        options.propagate = true;
        break;
    case TerrainOcclusionSceneMode::Holdout:
        options.support = true;
        options.propagate = true;
        options.holdout = true;
        break;
    case TerrainOcclusionSceneMode::HoldoutUnsupported:
        options.propagate = true;
        options.holdout = true;
        break;
    case TerrainOcclusionSceneMode::NotPropagatedBase:
        options.support = true;
        break;
    case TerrainOcclusionSceneMode::NotPropagated:
        options.support = true;
        options.holdout = true;
        break;
    case TerrainOcclusionSceneMode::Count:
        break;
    }

    return options;
}

rocks::Mat4d TerrainOcclusionSceneWall(double cubeHalf) noexcept {
    return rocks::Mat4d::Scale(TerrainOcclusionWallHalf * (1.0 / cubeHalf)) *
           rocks::Mat4d::Translation(TerrainOcclusionWallCenter);
}

rocks::render::TerrainRenderDesc
TerrainOcclusionSceneDesc(rocks::uint32 component, rocks::render::RenderHandle heightmap,
                          rocks::Span<const rocks::render::RenderMaterialId> materials,
                          rocks::Span<const rocks::uint8> lodToMaterial, bool holdout) noexcept {
    rocks::render::TerrainRenderDesc desc =
        TerrainSceneDesc(0, 0, heightmap, materials, lodToMaterial);
    const bool mountain = component == TerrainOcclusionSceneMountain;
    const rocks::Vec3d origin = mountain ? TerrainOcclusionMountainOrigin
                                : component == TerrainOcclusionSceneBehindWall
                                    ? TerrainOcclusionBehindWallOrigin
                                    : TerrainOcclusionBehindMountainOrigin;
    // component마다 LOD 격자가 따로다(서로 이웃이 아니다).
    desc.lodGroupKey = static_cast<rocks::uint64>(component) + 1;
    desc.localToWorld = rocks::Mat4d::Scale(rocks::Vec3d(TerrainSceneQuadSize, TerrainSceneQuadSize,
                                                         TerrainSceneQuadSize)) *
                        rocks::Mat4d::Translation(origin);
    desc.actorWorldPosition = origin;
    if (mountain) {
        const double half = TerrainSceneRidgeHeight * 0.5;
        desc.localBounds.center.z = half;
        desc.localBounds.extent.z = half;
        desc.localBounds.sphereRadius = desc.localBounds.extent.Length();
    }

    desc.bounds.origin = origin + desc.localBounds.center * TerrainSceneQuadSize;
    desc.bounds.boxExtent = desc.localBounds.extent * TerrainSceneQuadSize;
    desc.bounds.sphereRadius = desc.localBounds.sphereRadius * TerrainSceneQuadSize;
    desc.holdout = holdout;
    return desc;
}

rocks::usize TerrainOcclusionArgWords(rocks::Span<const TerrainDrawRecord> draws,
                                      rocks::uint32 blockStart, rocks::uint32 phase) noexcept {
    rocks::usize words = 0;
    for (const TerrainDrawRecord& draw : draws) {
        if (PhaseOf(draw) == phase && draw.blockStart == blockStart) {
            const rocks::usize end = (static_cast<rocks::usize>(draw.indirectArg) + 1) *
                                     rocks::render::IndirectArgsUints;
            words = end > words ? end : words;
        }
    }

    return words;
}

bool ReadTerrainOcclusionInstances(
    rocks::Span<const TerrainDrawRecord> draws, rocks::uint32 blockStart,
    const rocks::Span<const rocks::uint32> (&args)[TerrainOcclusionScenePhases],
    TerrainOcclusionSceneReadback::View& out) noexcept {
    for (auto& phase : out.instances) {
        for (rocks::uint32& count : phase) {
            count = TerrainOcclusionSceneNoDraw;
        }
    }

    for (const TerrainDrawRecord& draw : draws) {
        const rocks::uint32 phase = PhaseOf(draw);
        if (phase == TerrainOcclusionScenePhases || draw.blockStart != blockStart) {
            continue;
        }

        const rocks::usize at =
            static_cast<rocks::usize>(draw.indirectArg) * rocks::render::IndirectArgsUints +
            TerrainOcclusionInstanceWord;
        // component와 단계마다 그리기는 하나다.
        if (draw.row >= TerrainOcclusionSceneComponents || at >= args[phase].Size() ||
            out.instances[phase][draw.row] != TerrainOcclusionSceneNoDraw) {
            return false;
        }

        out.instances[phase][draw.row] = args[phase][at];
    }

    return true;
}

void CheckTerrainOcclusionScene(const rocks::Array<TerrainOcclusionSceneReadback>& runs,
                                TerrainOcclusionSceneCheck check) noexcept {
    using Mode = TerrainOcclusionSceneMode;
    bool present = runs.Size() == TerrainOcclusionSceneRunCount;
    for (rocks::uint32 index = 0; present && index < TerrainOcclusionSceneRunCount; ++index) {
        present = runs[index].present &&
                  runs[index].frames.Size() ==
                      TerrainOcclusionSceneOptionsOf(static_cast<Mode>(index)).frames;
    }

    check(present, "scene TO renders every frame of every run");
    if (!present) {
        return;
    }

    CheckOccludedRun(RunOf(runs, Mode::Occlusion), check);
    CheckUnoccludedRun(RunOf(runs, Mode::NoOcclusion), check);
    CheckSamePictures(RunOf(runs, Mode::Occlusion), RunOf(runs, Mode::NoOcclusion), check);
    for (rocks::uint32 view = 0; view < TerrainOcclusionSceneViewCount; ++view) {
        const char* name = TerrainOcclusionViewNames[view];
        const auto viewOf = [&](Mode mode) noexcept -> const OcclusionRun::View& {
            return RunOf(runs, mode).frames[0].views[view];
        };
        CheckHoldoutPixels(name, viewOf(Mode::NoTerrain), viewOf(Mode::HoldoutBase),
                           viewOf(Mode::Holdout), RunOf(runs, Mode::Holdout).size, check);
        char message[TerrainOcclusionMessageBytes];
        snprintf(message, sizeof(message),
                 "scene TO %s terrain holdout is off without renderer support", name);
        check(SameBytes(viewOf(Mode::HoldoutUnsupported).color, viewOf(Mode::HoldoutBase).color),
              message);
        snprintf(message, sizeof(message),
                 "scene TO %s terrain holdout is off without alpha propagation", name);
        check(SameBytes(viewOf(Mode::NotPropagated).color, viewOf(Mode::NotPropagatedBase).color),
              message);
    }
}

} // namespace sandbox
