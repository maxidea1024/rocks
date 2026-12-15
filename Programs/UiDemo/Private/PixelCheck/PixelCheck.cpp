#include "PixelCheck.h"

#include "../DemoCapture.h"
#include "../DemoFiles.h"
#include "PixelCompare.h"
#include "PixelScenes.h"

#include <Core/AtomicFileWrite.h>
#include <Core/Diagnostics/Log.h>
#include <Core/FileRead.h>
#include <Core/ScopeExit.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>
#include <RasterCodec/RasterEncode.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiRender/VectorImageAtlas.h>
#include <UiWindowHost/Text/FontText.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogPixelCheck{"UiDemo.PixelCheck"};
// 장면 바탕색이다(내용이 덮지 않는 화소).
constexpr LinearColor PixelCheckClear{0.025f, 0.03f, 0.04f, 1};
// 장면 앞에 올리는 수동 시계 간격(초)이다(60 Hz 한 프레임 — 20.3절 결정성).
constexpr double PixelCheckFrameSeconds = 1.0 / 60.0;
// 기준 PNG 읽기 상한이다.
constexpr uint64 PixelReferenceMaxBytes = 16ull * 1024 * 1024;
// 렌더 타깃 배치 배율이다(캡처는 배율 1 — 19.2절).
constexpr float PixelCheckLayoutScale = 1;

// 장면을 그려 RGBA8을 읽는다.
Result<void> RenderPixelScene(Allocator& allocator, UiRenderer& renderer, VectorImageAtlas& icons,
                              FontText& font, const PixelScene& scene,
                              Array<uint8>& rgba) noexcept {
    auto root = scene.build(allocator);
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    auto target = renderer.CreateRenderTarget(scene.width, scene.height, UiTextureSampling::Image);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    ROCKS_ON_SCOPE_EXIT {
        renderer.ReleaseTexture(target.Value());
    };
    // 실행마다 같은 위상에서 찍히도록 수동 시계를 쓴다(Docs/Design/UiToolkit 20.3절).
    ManualClock clock;
    Application app(allocator);
    app.SetClock(clock.Function());
    app.SetRoot(root.Value());
    app.SetVectorImageResolver(&icons);
    ROCKS_ON_SCOPE_EXIT {
        app.SetRoot({});
    };
    clock.Advance(PixelCheckFrameSeconds);
    app.BeginFrame();
    if (auto synced = SyncCaptureCulture(app, font); !synced) {
        return synced;
    }

    const Vec2 size(static_cast<float>(scene.width), static_cast<float>(scene.height));
    if (auto arranged = app.PrepareLayout(Geometry::Root(size, {}), PixelCheckLayoutScale);
        !arranged) {
        return arranged;
    }

    if (auto captured =
            RecordAndCapture(allocator, renderer, target.Value(), app, root.Value(), icons, font,
                             scene.width, scene.height, 0, PixelCheckClear, rgba);
        !captured) {
        return captured;
    }

    const usize expected = static_cast<usize>(scene.width) * scene.height * PixelRgbaBytes;
    return rgba.Size() == expected ? Result<void>::Success()
                                   : Result<void>::Failure(ErrorCode::CorruptData);
}

// RGBA8을 PNG로 directory/name에 쓴다.
Result<void> WritePixelPng(Allocator& allocator, StringView directory, StringView name,
                           Span<const uint8> rgba, uint32 width, uint32 height) noexcept {
    raster::RasterImage image(allocator);
    image.format = raster::PixelFormat::RGBA8;
    image.width = width;
    image.height = height;
    if (auto copied = image.pixels.TryAppend(rgba); !copied) {
        return copied;
    }

    Array<uint8> png(allocator);
    if (auto encoded = raster::EncodePng(image, allocator, png); !encoded) {
        return encoded;
    }

    auto saved =
        WriteFileAtomically(platform::PhysicalFileSystem(), allocator, directory, name, png.View());
    return saved ? Result<void>::Success() : Result<void>::Failure(saved.Error());
}

// 기준 PNG를 읽어 RGBA8로 푼다. 파일이 없으면 existed = false로 성공한다. RGBA8이 아니면
// Unsupported다.
Result<void> ReadPixelReference(Allocator& allocator, StringView path, raster::RasterImage& out,
                                bool& existed) noexcept {
    Array<uint8> bytes(allocator);
    if (auto read = ReadWholeFile(platform::PhysicalFileSystem(), path, PixelReferenceMaxBytes,
                                  bytes, existed);
        !read || !existed) {
        return read;
    }

    raster::DecodeResult decoded(allocator);
    if (auto png = raster::DecodePng(allocator, bytes.View(), {}, decoded); !png) {
        return png;
    }

    if (decoded.image.format != raster::PixelFormat::RGBA8) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    out = Move(decoded.image);
    return Result<void>::Success();
}

// 실패한 장면의 실제·차이 그림을 쓴다(쓰기 실패는 Error로 남기고 판정은 바꾸지 않는다).
void WritePixelFailureImages(Allocator& allocator, const PixelScene& scene,
                             const PixelCheckOptions& options, Span<const uint8> actual,
                             const raster::RasterImage* reference) noexcept {
    StringBuilder<> name(allocator);
    if (!name.TryAppendFormat("{}-{}-{}-actual.png", scene.name, options.backend, options.lane) ||
        !WritePixelPng(allocator, PixelCheckOutputDirectory, name.View(), actual, scene.width,
                       scene.height)) {
        Log::Error(LogPixelCheck, "The actual image of {Scene} could not be written", scene.name);
    }

    if (reference == nullptr) {
        return;
    }

    Array<uint8> difference(allocator);
    name.Clear();
    if (!MakePixelDifferenceImage(actual, reference->pixels.View(), scene.width, scene.height,
                                  PixelChannelTolerance, difference) ||
        !name.TryAppendFormat("{}-{}-{}-diff.png", scene.name, options.backend, options.lane) ||
        !WritePixelPng(allocator, PixelCheckOutputDirectory, name.View(), difference.View(),
                       scene.width, scene.height)) {
        Log::Error(LogPixelCheck, "The difference image of {Scene} could not be written",
                   scene.name);
    }
}

// 장면 하나를 기준과 대조한다. 통과하면 true다.
bool CheckPixelScene(Allocator& allocator, const PixelScene& scene, StringView referenceDirectory,
                     const PixelCheckOptions& options, Span<const uint8> actual) noexcept {
    StringBuilder<> path(allocator);
    if (!path.TryAppendFormat("{}/{}.png", referenceDirectory, scene.name)) {
        Log::Error(LogPixelCheck, "The reference path of {Scene} could not be formed", scene.name);
        return false;
    }

    raster::RasterImage reference(allocator);
    bool existed = false;
    if (auto read = ReadPixelReference(allocator, path.View(), reference, existed); !read) {
        Log::Error(LogPixelCheck, "The reference image {Path} could not be read ({Error})",
                   path.View(), ErrorCodeName(read.Error()));
        WritePixelFailureImages(allocator, scene, options, actual, nullptr);
        return false;
    }

    if (!existed) {
        Log::Error(LogPixelCheck,
                   "The reference image {Path} is missing; write it with --pixel-check "
                   "--write-reference on D3D11 WARP and check it by eye",
                   path.View());
        WritePixelFailureImages(allocator, scene, options, actual, nullptr);
        return false;
    }

    if (reference.width != scene.width || reference.height != scene.height) {
        Log::Error(LogPixelCheck,
                   "{Scene} ({Backend}, {Lane}) is {Width}x{Height} but its reference is "
                   "{ReferenceWidth}x{ReferenceHeight}",
                   scene.name, options.backend, options.lane, scene.width, scene.height,
                   reference.width, reference.height);
        WritePixelFailureImages(allocator, scene, options, actual, nullptr);
        return false;
    }

    auto compared = ComparePixels(actual, reference.pixels.View(), scene.width, scene.height,
                                  PixelChannelTolerance);
    if (!compared) {
        Log::Error(LogPixelCheck, "{Scene} could not be compared ({Error})", scene.name,
                   ErrorCodeName(compared.Error()));
        return false;
    }

    const PixelDifference& difference = compared.Value();
    if (WithinPixelLimits(difference, scene.width, scene.height)) {
        Log::Info(LogPixelCheck,
                  "{Scene} ({Backend}, {Lane}) matches (max channel difference "
                  "{Max}, {Count} different pixels)",
                  scene.name, options.backend, options.lane,
                  static_cast<uint32>(difference.maxChannelDifference), difference.differentPixels);
        return true;
    }

    Log::Error(LogPixelCheck,
               "{Scene} ({Backend}, {Lane}) differs from its reference: {Count} pixels differ "
               "(max channel difference {Max}, first at {X},{Y})",
               scene.name, options.backend, options.lane, difference.differentPixels,
               static_cast<uint32>(difference.maxChannelDifference), difference.firstX,
               difference.firstY);
    WritePixelFailureImages(allocator, scene, options, actual, &reference);
    return false;
}

} // namespace

int RunPixelCheck(Allocator& allocator, UiRenderer& renderer, VectorImageAtlas& icons,
                  FontText& font, const PixelCheckOptions& options) noexcept {
    String referenceDirectory(allocator);
    if (auto found = RepositoryPath(PixelReferenceDirectory, referenceDirectory); !found) {
        Log::Error(LogPixelCheck, "The pixel reference directory could not be found ({Error})",
                   ErrorCodeName(found.Error()));
        return PixelCheckFailedExitCode;
    }

    bool passed = true;
    Array<uint8> rgba(allocator);
    StringBuilder<> name(allocator);
    for (const PixelScene& scene : PixelScenes()) {
        if (auto rendered = RenderPixelScene(allocator, renderer, icons, font, scene, rgba);
            !rendered) {
            Log::Error(LogPixelCheck, "{Scene} ({Backend}, {Lane}) could not be drawn ({Error})",
                       scene.name, options.backend, options.lane, ErrorCodeName(rendered.Error()));
            passed = false;
            continue;
        }

        if (!options.writeReference) {
            passed = CheckPixelScene(allocator, scene, referenceDirectory.View(), options,
                                     rgba.View()) &&
                     passed;
            continue;
        }

        name.Clear();
        if (!name.TryAppendFormat("{}.png", scene.name) ||
            !WritePixelPng(allocator, referenceDirectory.View(), name.View(), rgba.View(),
                           scene.width, scene.height)) {
            Log::Error(LogPixelCheck, "The reference image of {Scene} could not be written",
                       scene.name);
            passed = false;
            continue;
        }

        Log::Info(LogPixelCheck, "Wrote the reference image {Directory}/{Name} ({Backend}, {Lane})",
                  referenceDirectory.View(), name.View(), options.backend, options.lane);
    }

    return passed ? 0 : PixelCheckFailedExitCode;
}

} // namespace rocks::ui
