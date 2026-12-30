#include "MaterialSceneShadingModels.h"

#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <RenderData/MaterialEnums.h>
#include <Renderer/ContactShadows.h>
#include <Renderer/GBufferEncoding.h>
#include <Renderer/LightGrid.h>
#include <stdio.h>
#include <string.h>

// 장면 T(Docs/Design/Renderer 34.2절 RS10e2 — Deferred contact shadow) 대조다.
namespace sandbox {

namespace {

// GPU(RGBA16Float 셋 — 켬·끔·광원 끔)와 CPU 식의 채널 허용 오차: 절대 + 상대(half 반올림 셋)다.
constexpr double ContactSceneAbsoluteTolerance = 2.0e-3;
constexpr double ContactSceneRelativeTolerance = 4.0e-3;
// 가려진 픽셀 하한(34.4절 RS10e2 완료 기준)과, 가림이 장면 색을 바꿨다고 보는 차(허용의 배수)와
// 그런 픽셀 하한(민감도 — 그림자 맵이 이미 가린 픽셀은 contact가 색을 바꾸지 않으므로 그림자 맵
// 없는 큐브 둘레만 센다)이다.
constexpr rocks::uint32 ContactSceneMinOccludedPixels = 256;
constexpr double ContactSceneVisibleScale = 4.0;
constexpr rocks::uint32 ContactSceneMinVisiblePixels = 64;
// 처음 몇 어긋남만 출력한다.
constexpr rocks::uint32 ContactScenePrintedMismatches = 4;

rocks::Mat4d ContactSceneMatrix(const rocks::shader::ShaderFloat4x4& matrix) noexcept {
    rocks::Mat4d out;
    for (int row = 0; row < 4; ++row) {
        for (int column = 0; column < 4; ++column) {
            out.At(row, column) = matrix.m[row][column];
        }
    }

    return out;
}

bool ContactSceneSameBytes(const rocks::Array<rocks::uint8>& a,
                           const rocks::Array<rocks::uint8>& b) noexcept {
    return a.Size() == b.Size() && !a.IsEmpty() && memcmp(a.Data(), b.Data(), a.Size()) == 0;
}

double ContactSceneLargest(const rocks::Vec3d& value) noexcept {
    return rocks::math::Max(rocks::math::Abs(value.x),
                            rocks::math::Max(rocks::math::Abs(value.y), rocks::math::Abs(value.z)));
}

// readback(그림자 프레임 깊이·간접광 프레임 GBuffer·view 상수)을 CPU 참조 입력으로 옮긴다. 표면은
// 조명 pass가 보는 불투명 픽셀(하늘·Unlit 아님)이고 caster 비트는 모든 픽셀에 채운다.
bool ContactSceneFillInputs(const ShadingModelSceneReadback& run, rocks::Array<float>& deviceZ,
                            rocks::Array<rocks::render::ContactShadowSurface>& surfaces,
                            rocks::render::ContactShadowReferenceInputs& inputs) noexcept {
    using rocks::usize;
    const usize pixelCount = static_cast<usize>(run.size.x) * run.size.y;
    if (!deviceZ.TryResize(pixelCount) || !surfaces.TryResize(pixelCount)) {
        return false;
    }

    rocks::platform::MemoryCopy(deviceZ.Data(), run.contactDepth.Data(),
                                pixelCount * sizeof(float));
    for (usize pixel = 0; pixel < pixelCount; ++pixel) {
        rocks::render::GBufferTexels texels;
        rocks::platform::MemoryCopy(&texels.a, run.indirectGbufferA.Data() + pixel * 4, 4);
        rocks::platform::MemoryCopy(texels.b, run.indirectGbufferB.Data() + pixel * 4, 4);
        rocks::platform::MemoryCopy(texels.c, run.indirectGbufferC.Data() + pixel * 4, 4);
        if (!run.indirectGbufferD.IsEmpty()) {
            rocks::platform::MemoryCopy(texels.d, run.indirectGbufferD.Data() + pixel * 4, 4);
        }

        const rocks::render::GBufferSurface stored =
            rocks::render::DecodeGBuffer(texels, {run.clearCoatBottomNormal, run.irisNormal});
        rocks::render::ContactShadowSurface& surface = surfaces[pixel];
        surface.shadingModel = stored.shadingModel;
        surface.opacity = stored.opacity;
        surface.casts =
            rocks::render::ContactShadowCasts(stored.perObjectData, stored.shadingModel);
        surface.valid =
            deviceZ[pixel] > 0.0f &&
            stored.shadingModel != static_cast<rocks::uint32>(rocks::ShadingModel::Unlit);
    }

    const rocks::render::ViewConstants& constants = run.contactConstants;
    inputs.bufferSize = run.size;
    inputs.deviceZ = deviceZ.View();
    inputs.surfaces = surfaces.View();
    inputs.viewRectMin = rocks::IntVec2(static_cast<rocks::int32>(constants.viewRectMin.x),
                                        static_cast<rocks::int32>(constants.viewRectMin.y));
    inputs.viewRectSize = rocks::IntVec2(static_cast<rocks::int32>(constants.renderSize.x),
                                         static_cast<rocks::int32>(constants.renderSize.y));
    inputs.translatedWorldToClip = ContactSceneMatrix(constants.translatedWorldToClip);
    inputs.translatedWorldToView = ContactSceneMatrix(constants.translatedWorldToView);
    inputs.viewToClip = ContactSceneMatrix(constants.viewToClip);
    inputs.clipToView = ContactSceneMatrix(constants.clipToView);
    inputs.clipToTranslatedWorld = ContactSceneMatrix(constants.clipToTranslatedWorld);
    inputs.frameIndexMod8 = constants.frameIndexMod8;
    return true;
}

// 장면 T 판 하나가 대조할 readback을 다 읽었는가다.
bool ContactSceneRunReady(const ShadingModelSceneReadback& run, rocks::IntVec2 size) noexcept {
    const rocks::usize pixelCount = static_cast<rocks::usize>(size.x) * size.y;
    const rocks::usize colorBytes = pixelCount * 4 * sizeof(rocks::uint16);
    return run.present && run.size == size && run.shadowedDeferred.Size() == colorBytes &&
           run.shadowedForward.Size() == colorBytes && run.directDeferred.Size() == colorBytes &&
           run.directForward.Size() == colorBytes;
}

// CPU 참조를 돌릴 판(깊이·GBuffer·광원 데이터)을 다 읽었는가다.
bool ContactSceneReferenceReady(const ShadingModelSceneReadback& run) noexcept {
    const rocks::usize pixelCount = static_cast<rocks::usize>(run.size.x) * run.size.y;
    const rocks::usize targetBytes = pixelCount * 4;
    return run.contactPresent && run.directionalShadowPlaced &&
           run.contactDepth.Size() == pixelCount * sizeof(float) &&
           run.contactLightData.Size() >= rocks::render::ForwardLightFloat4Count &&
           run.indirectGbufferA.Size() == targetBytes &&
           run.indirectGbufferB.Size() == targetBytes &&
           run.indirectGbufferC.Size() == targetBytes &&
           (run.indirectGbufferD.IsEmpty() || run.indirectGbufferD.Size() == targetBytes);
}

} // namespace

void CheckContactShadowScene(const char* label, const ShadingModelSceneReadback& on,
                             const ShadingModelSceneReadback& off,
                             const ShadingModelSceneReadback& lightOff, rocks::Allocator& allocator,
                             ShadingModelSceneCheck check) noexcept {
    using rocks::uint32;
    using rocks::usize;
    const usize pixelCount = static_cast<usize>(on.size.x) * on.size.y;
    const ShadingModelSceneReadback* runs[] = {&on, &off, &lightOff};
    bool ready = ContactSceneReferenceReady(on);
    for (const ShadingModelSceneReadback* run : runs) {
        ready = ready && ContactSceneRunReady(*run, on.size);
    }

    check(ready, "scene T frames, depth, GBuffer and light data read back");
    if (!ready) {
        return;
    }

    // 세 판은 노출이 같다(그림자 프레임 장면 색을 선형으로 섞는다).
    check(on.view.preExposure == off.view.preExposure &&
              on.view.preExposure == lightOff.view.preExposure,
          "scene T runs share the view pre-exposure");
    // contact shadow는 그림자 광원만(직접광 프레임은 그림자 없음)·Deferred만(Forward+는 UE처럼
    // 없다) 이다.
    check(ContactSceneSameBytes(on.directDeferred, off.directDeferred) &&
              ContactSceneSameBytes(on.directForward, off.directForward),
          "scene T contact shadows leave the frame without dynamic shadows unchanged");
    check(ContactSceneSameBytes(on.shadowedForward, off.shadowedForward),
          "scene T contact shadows leave the forward view unchanged");

    rocks::Array<float> deviceZ(allocator);
    rocks::Array<rocks::render::ContactShadowSurface> surfaces(allocator);
    rocks::Array<float> occlusion(allocator);
    rocks::Array<rocks::uint8> ambiguous(allocator);
    rocks::render::ContactShadowReferenceInputs inputs;
    const bool built = occlusion.TryResize(pixelCount) && ambiguous.TryResize(pixelCount) &&
                       ContactSceneFillInputs(on, deviceZ, surfaces, inputs);
    check(built, "scene T CPU reference allocates");
    if (!built) {
        return;
    }

    // 광원 데이터는 directional이 먼저다(장면 T directional 하나 — 24.4절).
    const rocks::render::ContactShadowLight light =
        rocks::render::ContactShadowLightFromPacked(on.contactLightData.Data());
    check(light.eligible && light.castsShadows && light.directional &&
              light.length == (on.contactWorldSpace ? -on.contactLength : on.contactLength),
          "scene T directional light data carries the contact shadow settings");
    const bool computed = rocks::render::ComputeContactShadowReference(
        light, inputs, occlusion.View(), ambiguous.View());
    check(computed, "scene T CPU contact shadow reference runs");
    if (!computed) {
        return;
    }

    uint32 compared = 0;
    uint32 boundary = 0;
    uint32 occluded = 0;
    uint32 visible = 0;
    uint32 mismatches = 0;
    uint32 unoccludedChanged = 0;
    double largest = 0.0;
    for (usize pixel = 0; pixel < pixelCount; ++pixel) {
        if (ambiguous[pixel] != 0) {
            ++boundary;
            continue;
        }

        const rocks::Vec3d actual = ShadingModelColorAt(on.shadowedDeferred, pixel);
        const rocks::Vec3d contactOff = ShadingModelColorAt(off.shadowedDeferred, pixel);
        if (occlusion[pixel] == 0.0f) {
            // 가림이 없으면 셰이더 곱이 1이라 byte까지 같다.
            unoccludedChanged += memcmp(on.shadowedDeferred.Data() + pixel * 8,
                                        off.shadowedDeferred.Data() + pixel * 8, 8) == 0
                                     ? 0u
                                     : 1u;
            continue;
        }

        ++compared;
        ++occluded;
        const rocks::Vec3d base = ShadingModelColorAt(lightOff.shadowedDeferred, pixel);
        const double keep = 1.0 - static_cast<double>(occlusion[pixel]);
        const rocks::Vec3d expected = base + (contactOff - base) * keep;
        const double tolerance =
            ContactSceneAbsoluteTolerance +
            ContactSceneRelativeTolerance *
                rocks::math::Max(ContactSceneLargest(contactOff), ContactSceneLargest(base));
        const double error = ContactSceneLargest(actual - expected);
        largest = rocks::math::Max(largest, error);
        if (error > tolerance) {
            if (mismatches < ContactScenePrintedMismatches) {
                printf(
                    "    %s scene T pixel (%d, %d): got (%.5f, %.5f, %.5f) expected (%.5f, %.5f, "
                    "%.5f) occlusion %.4f\n",
                    label, static_cast<int>(pixel % on.size.x), static_cast<int>(pixel / on.size.x),
                    actual.x, actual.y, actual.z, expected.x, expected.y, expected.z,
                    static_cast<double>(occlusion[pixel]));
            }

            ++mismatches;
        }

        if (ContactSceneLargest(actual - contactOff) > ContactSceneVisibleScale * tolerance) {
            ++visible;
        }
    }

    printf("    %s scene T contact shadow (%s length %.2f, intensity %.2f/%.2f): occluded %u, "
           "boundary %u, visible %u, mismatches %u, unoccluded changed %u, largest %.6f\n",
           label, on.contactWorldSpace ? "world" : "screen", static_cast<double>(on.contactLength),
           static_cast<double>(on.contactCastingIntensity),
           static_cast<double>(on.contactNonCastingIntensity), occluded, boundary, visible,
           mismatches, unoccludedChanged, largest);
    check(compared > 0 && mismatches == 0 && unoccludedChanged == 0,
          "scene T deferred lighting matches the CPU contact shadow reference");
    check(occluded >= ContactSceneMinOccludedPixels,
          "scene T contact shadows occlude enough pixels");
    check(visible >= ContactSceneMinVisiblePixels,
          "scene T contact shadows visibly darken the shadowed frame");
}

void CheckTranslucentContactShadowScene(const char* label, const ShadingModelSceneReadback& on,
                                        const ShadingModelSceneReadback& off,
                                        const ShadingModelSceneReadback& lightOff,
                                        const ShadingModelSceneReadback& background,
                                        const ShadingModelSceneReadback& backgroundLightOff,
                                        rocks::uint32 slab, rocks::Allocator& allocator,
                                        ShadingModelSceneCheck check) noexcept {
    using rocks::uint32;
    using rocks::usize;
    const usize pixelCount = static_cast<usize>(on.size.x) * on.size.y;
    const ShadingModelSceneReadback* runs[] = {&on, &off, &lightOff, &background,
                                               &backgroundLightOff};
    bool ready = ContactSceneReferenceReady(on) && on.pixels.Size() == pixelCount;
    for (const ShadingModelSceneReadback* run : runs) {
        ready = ready && ContactSceneRunReady(*run, on.size) &&
                run->view.preExposure == on.view.preExposure;
    }

    check(ready, "scene T translucent frames, depth, GBuffer and light data read back");
    if (!ready) {
        return;
    }

    // Forward+ view의 반투명은 contact가 없다(UE FORWARD_SHADING — 34.2절 RS10f).
    check(ContactSceneSameBytes(on.shadowedForward, off.shadowedForward),
          "scene T translucent contact shadows leave the forward view unchanged");

    rocks::Array<float> deviceZ(allocator);
    rocks::Array<rocks::render::ContactShadowSurface> surfaces(allocator);
    rocks::Array<rocks::Vec3d> positions(allocator);
    rocks::Array<float> occlusion(allocator);
    rocks::Array<rocks::uint8> ambiguous(allocator);
    rocks::render::ContactShadowReferenceInputs inputs;
    bool built = positions.TryResize(pixelCount) && occlusion.TryResize(pixelCount) &&
                 ambiguous.TryResize(pixelCount) &&
                 ContactSceneFillInputs(on, deviceZ, surfaces, inputs);
    check(built, "scene T translucent CPU reference allocates");
    if (!built) {
        return;
    }

    // 수신자는 판 표면(CPU 기하 — 안쪽 픽셀, DefaultLit)이다. 맞은 픽셀의 caster 비트는 불투명
    // GBuffer 그대로다.
    const auto slabAt = [&](rocks::int32 x, rocks::int32 y) noexcept {
        const ShadingModelPixel& pixel = on.pixels[static_cast<usize>(y) * on.size.x + x];
        return pixel.id != ShadingModelSceneMiss && pixel.id / 8 == slab;
    };
    for (rocks::int32 y = 0; y < on.size.y; ++y) {
        for (rocks::int32 x = 0; x < on.size.x; ++x) {
            const usize index = static_cast<usize>(y) * on.size.x + x;
            bool interior = x > 0 && y > 0 && x + 1 < on.size.x && y + 1 < on.size.y;
            for (rocks::int32 dy = -1; dy <= 1 && interior; ++dy) {
                for (rocks::int32 dx = -1; dx <= 1; ++dx) {
                    interior = interior && slabAt(x + dx, y + dy);
                }
            }

            rocks::render::ContactShadowSurface& surface = surfaces[index];
            surface.valid = interior;
            surface.shadingModel = static_cast<uint32>(rocks::ShadingModel::DefaultLit);
            surface.opacity = 0.0;
            positions[index] = on.pixels[index].position - on.view.cameraLocation;
        }
    }

    inputs.positions = positions.View();
    inputs.materialRule = true;
    const rocks::render::ContactShadowLight light =
        rocks::render::ContactShadowLightFromPacked(on.contactLightData.Data());
    check(light.directional && light.length == 0.0f,
          "scene T translucent runs keep the directional contact shadow length at zero");
    built = rocks::render::ComputeContactShadowReference(light, inputs, occlusion.View(),
                                                         ambiguous.View());
    check(built, "scene T translucent CPU contact shadow reference runs");
    if (!built) {
        return;
    }

    uint32 slabPixels = 0;
    uint32 boundary = 0;
    uint32 occluded = 0;
    uint32 visible = 0;
    uint32 mismatches = 0;
    uint32 unoccludedChanged = 0;
    double largest = 0.0;
    for (usize pixel = 0; pixel < pixelCount; ++pixel) {
        if (!surfaces[pixel].valid) {
            continue;
        }

        ++slabPixels;
        if (ambiguous[pixel] != 0) {
            ++boundary;
            continue;
        }

        const rocks::Vec3d actual = ShadingModelColorAt(on.shadowedDeferred, pixel);
        const rocks::Vec3d contactOff = ShadingModelColorAt(off.shadowedDeferred, pixel);
        if (occlusion[pixel] == 0.0f) {
            unoccludedChanged += memcmp(on.shadowedDeferred.Data() + pixel * 8,
                                        off.shadowedDeferred.Data() + pixel * 8, 8) == 0
                                     ? 0u
                                     : 1u;
            continue;
        }

        ++occluded;
        // Additive: 장면 색 = 배경 + α·조명이라 α·directional 몫 = (끈 판 − 배경) − (광원 끈 판 −
        // 광원 끈 배경)이다.
        const rocks::Vec3d directional =
            (contactOff - ShadingModelColorAt(background.shadowedDeferred, pixel)) -
            (ShadingModelColorAt(lightOff.shadowedDeferred, pixel) -
             ShadingModelColorAt(backgroundLightOff.shadowedDeferred, pixel));
        const rocks::Vec3d expected =
            contactOff - directional * static_cast<double>(occlusion[pixel]);
        const double tolerance =
            ContactSceneAbsoluteTolerance +
            ContactSceneRelativeTolerance *
                rocks::math::Max(ContactSceneLargest(contactOff), ContactSceneLargest(directional));
        const double error = ContactSceneLargest(actual - expected);
        largest = rocks::math::Max(largest, error);
        if (error > tolerance) {
            if (mismatches < ContactScenePrintedMismatches) {
                printf("    %s scene T translucent pixel (%d, %d): got (%.5f, %.5f, %.5f) expected "
                       "(%.5f, %.5f, %.5f) occlusion %.4f\n",
                       label, static_cast<int>(pixel % on.size.x),
                       static_cast<int>(pixel / on.size.x), actual.x, actual.y, actual.z,
                       expected.x, expected.y, expected.z, static_cast<double>(occlusion[pixel]));
            }

            ++mismatches;
        }

        if (ContactSceneLargest(actual - contactOff) > ContactSceneVisibleScale * tolerance) {
            ++visible;
        }
    }

    printf("    %s scene T translucent contact shadow: slab %u, occluded %u, boundary %u, "
           "visible %u, mismatches %u, unoccluded changed %u, largest %.6f\n",
           label, slabPixels, occluded, boundary, visible, mismatches, unoccludedChanged, largest);
    check(occluded > 0 && mismatches == 0 && unoccludedChanged == 0,
          "scene T translucent lighting matches the CPU material contact shadow reference");
    check(occluded >= ContactSceneMinOccludedPixels,
          "scene T translucent contact shadows occlude enough pixels");
    check(visible >= ContactSceneMinVisiblePixels,
          "scene T translucent contact shadows visibly darken the slab");
}

} // namespace sandbox
