#include "PixelCheck.h"

#include "../DemoCapture.h"
#include "../DemoFiles.h"
#include "../DistanceFieldFont.h"
#include "PixelCompare.h"
#include "PixelMask.h"
#include "PixelSandboxHud.h"
#include "PixelScenes.h"

#include <Core/AtomicFileWrite.h>
#include <Core/Diagnostics/Log.h>
#include <Core/FileRead.h>
#include <Core/Math/Color.h>
#include <Core/ScopeExit.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>
#include <RasterCodec/RasterEncode.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiRender/VectorImageAtlas.h>
#include <UiWindowHost/Text/FontText.h>
#include <UiWorld/GameViewportDpiScale.h>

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
// 장면 SandboxHud의 바탕이다(Sandbox --hud-only 화면 바탕과 같은 불투명 검정 — UG6b 1·2항).
constexpr LinearColor SandboxHudPixelClear{0, 0, 0, 1};

// 장면 SandboxHud의 테이블 칸이다(트리는 options.sandboxHud — build·mask 없음).
constexpr PixelScene SandboxHudPixelScene{.name = SandboxHudPixelSceneName,
                                          .width = SandboxHudPixelWidth,
                                          .height = SandboxHudPixelHeight};

// root를 scene 크기·layoutScale로 배치해 clear 바탕에 그려 RGBA8을 읽는다.
Result<void> RenderPixelRoot(Allocator& allocator, UiRenderer& renderer, VectorImageAtlas& icons,
                             FontText& font, const PixelScene& scene,
                             const SharedPtr<Element>& root, float layoutScale, LinearColor clear,
                             Array<uint8>& rgba) noexcept {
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
    app.SetRoot(root);
    app.SetVectorImageResolver(&icons);
    ROCKS_ON_SCOPE_EXIT {
        app.SetRoot({});
    };
    clock.Advance(PixelCheckFrameSeconds);
    app.BeginFrame();
    if (auto synced = SyncCaptureCulture(app, font); !synced) {
        return synced;
    }

    // 배율은 게임 viewport처럼 루트 변환이다(GameViewportUi — 논리 크기 = 화소 크기 / 배율).
    const Vec2 size(static_cast<float>(scene.width) / layoutScale,
                    static_cast<float>(scene.height) / layoutScale);
    const AffineTransform2D rootScale{.m00 = layoutScale, .m11 = layoutScale};
    if (auto arranged = app.PrepareLayout(Geometry::Root(size, rootScale), layoutScale);
        !arranged) {
        return arranged;
    }

    CaptureCounts counts;
    if (auto captured = RecordAndCapture(allocator, renderer, target.Value(), app, root, icons,
                                         font, scene.width, scene.height, 0, clear, rgba,
                                         scene.surfaces != PixelSceneSurfaces::Skip, &counts);
        !captured) {
        return captured;
    }

    // 표면 경로 장면이 표면을 만들지 않으면 표면 없는 경로와 그림이 같아 조용히 통과하므로 막는다.
    if (scene.surfaces == PixelSceneSurfaces::Require && counts.surfacePasses == 0) {
        Log::Error(LogPixelCheck,
                   "{Scene} recorded no retained surface pass; the surface path was not taken",
                   scene.name);
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 거리장 장면이 거리장으로 그리지 않으면(글리프가 모두 비트맵으로 대체되면) 막는다.
    if (scene.font == PixelSceneFont::DistanceField && counts.distanceFieldCommands == 0) {
        Log::Error(LogPixelCheck,
                   "{Scene} drew no distance field glyph; the distance field path was not taken",
                   scene.name);
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const usize expected = static_cast<usize>(scene.width) * scene.height * PixelRgbaBytes;
    return rgba.Size() == expected ? Result<void>::Success()
                                   : Result<void>::Failure(ErrorCode::CorruptData);
}

// 테이블 장면을 font(장면 글꼴)로 그려 RGBA8을 읽는다.
Result<void> RenderPixelScene(Allocator& allocator, UiRenderer& renderer, VectorImageAtlas& icons,
                              FontText& font, const PixelScene& scene,
                              Array<uint8>& rgba) noexcept {
    auto root = scene.build(allocator, font);
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    return RenderPixelRoot(allocator, renderer, icons, font, scene, root.Value(),
                           PixelCheckLayoutScale, PixelCheckClear, rgba);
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

// 실패 출력 그림 하나(`<장면>-<backend>-<lane>-<kind>.png`)를 쓴다.
Result<void> WritePixelOutput(Allocator& allocator, const PixelScene& scene,
                              const PixelCheckOptions& options, StringView kind,
                              Span<const uint8> rgba) noexcept {
    StringBuilder<> name(allocator);
    if (auto formatted = name.TryAppendFormat("{}-{}-{}-{}.png", scene.name, options.backend,
                                              options.lane, kind);
        !formatted) {
        return formatted;
    }

    return WritePixelPng(allocator, PixelCheckOutputDirectory, name.View(), rgba, scene.width,
                         scene.height);
}

// 실패한 장면의 실제·차이 그림을 쓴다(쓰기 실패는 원인과 함께 Error로 남기고 판정은 바꾸지
// 않는다). reference가 없으면 실제 그림만 쓴다. tolerance는 차이 그림의 다른 화소 기준이다.
void WritePixelFailureImages(Allocator& allocator, const PixelScene& scene,
                             const PixelCheckOptions& options, Span<const uint8> actual,
                             const raster::RasterImage* reference, uint8 tolerance) noexcept {
    if (auto written = WritePixelOutput(allocator, scene, options, "actual", actual); !written) {
        Log::Error(LogPixelCheck, "The actual image of {Scene} could not be written ({Error})",
                   scene.name, ErrorCodeName(written.Error()));
    }

    if (reference == nullptr) {
        return;
    }

    Array<uint8> difference(allocator);
    auto made = MakePixelDifferenceImage(actual, reference->pixels.View(), scene.width,
                                         scene.height, tolerance, difference);
    if (made) {
        made = WritePixelOutput(allocator, scene, options, "diff", difference.View());
    }

    if (!made) {
        Log::Error(LogPixelCheck, "The difference image of {Scene} could not be written ({Error})",
                   scene.name, ErrorCodeName(made.Error()));
    }
}

// 허용 영역 마스크가 있는 장면의 clip 누수를 센다(UO3b). 누수가 없으면 true다. 바탕은 캡처
// 바탕색(PixelCheckClear)을 sRGB 8비트로 바꾼 값이다(읽은 화소가 아니라 — 바탕이 오염돼도 잡는다).
// 누수가 있으면 실제 그림과 누수 화소를 빨강으로 칠한 그림(`-leaks.png`)을 쓴다.
bool CheckPixelLeaks(Allocator& allocator, const PixelScene& scene,
                     const PixelCheckOptions& options, Span<const uint8> actual) noexcept {
    if (scene.mask == nullptr) {
        return true;
    }

    PixelMask mask(allocator);
    auto built = mask.Reset(scene.width, scene.height);
    if (built) {
        built = scene.mask(mask);
    }

    if (!built) {
        Log::Error(LogPixelCheck, "The allowed mask of {Scene} could not be built ({Error})",
                   scene.name, ErrorCodeName(built.Error()));
        return false;
    }

    const Color clear = PixelCheckClear.ToSRGB();
    const uint8 background[PixelRgbaBytes] = {clear.r, clear.g, clear.b, clear.a};
    Array<uint8> marks(allocator);
    auto leaks =
        mask.CountLeaks(actual, background, ClipMaskAntialiasBand, PixelLeakTolerance, &marks);
    if (!leaks) {
        Log::Error(LogPixelCheck, "The clip leaks of {Scene} could not be counted ({Error})",
                   scene.name, ErrorCodeName(leaks.Error()));
        return false;
    }

    if (leaks.Value().count == 0) {
        return true;
    }

    Log::Error(LogPixelCheck,
               "{Scene} ({Backend} {Adapter}, {Lane}) draws outside its clips: {Count} pixels leak "
               "(first at {X},{Y})",
               scene.name, options.backend, options.adapter, options.lane, leaks.Value().count,
               leaks.Value().firstX, leaks.Value().firstY);
    WritePixelFailureImages(allocator, scene, options, actual, nullptr, PixelLeakTolerance);
    Array<uint8> marked(allocator);
    auto written = MakePixelMarkImage(actual, marks.View(), marked);
    if (written) {
        written = WritePixelOutput(allocator, scene, options, "leaks", marked.View());
    }

    if (!written) {
        Log::Error(LogPixelCheck, "The leak image of {Scene} could not be written ({Error})",
                   scene.name, ErrorCodeName(written.Error()));
    }

    return false;
}

// 장면 하나를 tolerance(장치의 대조 허용치)로 기준과 대조한다. 통과하면 true다.
bool CheckPixelScene(Allocator& allocator, const PixelScene& scene, StringView referenceDirectory,
                     const PixelCheckOptions& options, uint8 tolerance,
                     Span<const uint8> actual) noexcept {
    StringBuilder<> path(allocator);
    if (auto formatted = path.TryAppendFormat("{}/{}.png", referenceDirectory, scene.name);
        !formatted) {
        Log::Error(LogPixelCheck, "The reference path of {Scene} could not be formed ({Error})",
                   scene.name, ErrorCodeName(formatted.Error()));
        return false;
    }

    raster::RasterImage reference(allocator);
    bool existed = false;
    if (auto read = ReadPixelReference(allocator, path.View(), reference, existed); !read) {
        Log::Error(LogPixelCheck, "The reference image {Path} could not be read ({Error})",
                   path.View(), ErrorCodeName(read.Error()));
        WritePixelFailureImages(allocator, scene, options, actual, nullptr, tolerance);
        return false;
    }

    if (!existed) {
        Log::Error(LogPixelCheck,
                   "The reference image {Path} is missing; write it with --pixel-check "
                   "--write-reference on D3D11 WARP and check it by eye",
                   path.View());
        WritePixelFailureImages(allocator, scene, options, actual, nullptr, tolerance);
        return false;
    }

    if (reference.width != scene.width || reference.height != scene.height) {
        Log::Error(LogPixelCheck,
                   "{Scene} ({Backend} {Adapter}, {Lane}) is {Width}x{Height} but its reference "
                   "is {ReferenceWidth}x{ReferenceHeight}",
                   scene.name, options.backend, options.adapter, options.lane, scene.width,
                   scene.height, reference.width, reference.height);
        WritePixelFailureImages(allocator, scene, options, actual, nullptr, tolerance);
        return false;
    }

    auto compared =
        ComparePixels(actual, reference.pixels.View(), scene.width, scene.height, tolerance);
    if (!compared) {
        Log::Error(LogPixelCheck, "{Scene} could not be compared ({Error})", scene.name,
                   ErrorCodeName(compared.Error()));
        return false;
    }

    const PixelDifference& difference = compared.Value();
    if (WithinPixelLimits(difference, scene.width, scene.height)) {
        Log::Info(LogPixelCheck,
                  "{Scene} ({Backend} {Adapter}, {Lane}) matches within tolerance {Tolerance} "
                  "({Count} different pixels, max color difference {Color}, max alpha difference "
                  "{Alpha})",
                  scene.name, options.backend, options.adapter, options.lane,
                  static_cast<uint32>(tolerance), difference.differentPixels,
                  static_cast<uint32>(difference.maxColorDifference),
                  static_cast<uint32>(difference.maxAlphaDifference));
        return true;
    }

    Log::Error(
        LogPixelCheck,
        "{Scene} ({Backend} {Adapter}, {Lane}) differs from its reference beyond "
        "tolerance {Tolerance}: {Count} pixels differ (max color difference {Color}, max "
        "alpha difference {Alpha}, first at {X},{Y})",
        scene.name, options.backend, options.adapter, options.lane, static_cast<uint32>(tolerance),
        difference.differentPixels, static_cast<uint32>(difference.maxColorDifference),
        static_cast<uint32>(difference.maxAlphaDifference), difference.firstX, difference.firstY);
    WritePixelFailureImages(allocator, scene, options, actual, &reference, tolerance);
    return false;
}

// 장치의 대조 허용치다: 소프트웨어 D3D11·D3D12(WARP — 기준과 같은 래스터)는 0, 다른 장치는
// PixelOtherDeviceTolerance다(lane과 무관).
uint8 PixelToleranceFor(const PixelCheckOptions& options) noexcept {
    const bool warp = options.software && (options.backend == PixelReferenceBackend ||
                                           options.backend == PixelReferenceSiblingBackend);
    return warp ? PixelReferenceDeviceTolerance : PixelOtherDeviceTolerance;
}

// 거리장 장면을 장면마다 새 견본 글꼴로 그린다(앞 장면이 만든 글리프 cache·spread 이력에 기대지
// 않게 — 장면 결과가 테이블 순서와 무관하다). 글꼴은 장면 트리보다 오래 산다(트리는 RenderPixelScene
// 안에서 놓인다).
Result<void> RenderDistanceFieldScene(Allocator& allocator, UiRenderer& renderer,
                                      VectorImageAtlas& icons,
                                      const text::CompositeFontSpec& toolFonts,
                                      const PixelScene& scene, Array<uint8>& rgba) noexcept {
    FontText font(allocator, renderer);
    if (auto ready = InitializeDistanceFieldFont(allocator, font, toolFonts); !ready) {
        Log::Error(LogPixelCheck,
                   "The distance field font of {Scene} could not be initialized "
                   "({Error})",
                   scene.name, ErrorCodeName(ready.Error()));
        return ready;
    }

    return RenderPixelScene(allocator, renderer, icons, font, scene, rgba);
}

// 기준을 쓸 수 있는 장치(D3D11 소프트웨어 장치·lane Thread)인지다.
bool IsPixelReferenceDevice(const PixelCheckOptions& options) noexcept {
    return options.backend == PixelReferenceBackend && options.software &&
           options.lane == PixelCheckThreadLane;
}

} // namespace

int RunPixelCheck(Allocator& allocator, UiRenderer& renderer, VectorImageAtlas& icons,
                  FontText& font, const text::CompositeFontSpec& toolFonts,
                  const PixelCheckOptions& options) noexcept {
    if (options.writeReference && !IsPixelReferenceDevice(options)) {
        Log::Error(LogPixelCheck,
                   "--write-reference needs the D3D11 software device (WARP) and the Thread lane; "
                   "this run uses {Backend} {Adapter} (software {Software}) on the {Lane} lane",
                   options.backend, options.adapter,
                   options.software ? StringView("yes") : StringView("no"), options.lane);
        return PixelCheckFailedExitCode;
    }

    String referenceDirectory(allocator);
    if (auto found = RepositoryPath(PixelReferenceDirectory, referenceDirectory); !found) {
        Log::Error(LogPixelCheck, "The pixel reference directory could not be found ({Error})",
                   ErrorCodeName(found.Error()));
        return PixelCheckFailedExitCode;
    }

    const uint8 tolerance = PixelToleranceFor(options);
    bool passed = true;
    Array<uint8> rgba(allocator);
    StringBuilder<> name(allocator);
    // 테이블 장면 뒤에 SandboxHud(UG6b)를 본다. 쿠킹이 없으면 대조는 건너뛰고(기준 쓰기는 실패),
    // 쿠킹이 있는데 읽지 못하면(낡은 쿠킹) 실패다.
    const usize tableScenes = PixelScenes().Size();
    for (usize index = 0; index <= tableScenes; ++index) {
        const bool sandboxHud = index == tableScenes;
        const PixelScene& scene = sandboxHud ? SandboxHudPixelScene : PixelScenes()[index];
        if (sandboxHud && options.sandboxHudFailed) {
            Log::Error(LogPixelCheck,
                       "{Scene} failed: the TestContent cook at {Root} could not be "
                       "loaded (stale cook? run ui-sample-content and asset-cook)",
                       scene.name, options.sandboxHudCookRoot);
            passed = false;
            break;
        }

        if (sandboxHud && !options.sandboxHud) {
            if (options.writeReference) {
                Log::Error(LogPixelCheck,
                           "The {Scene} reference needs the TestContent cook at {Root} "
                           "(ui-sample-content and asset-cook)",
                           scene.name, options.sandboxHudCookRoot);
                passed = false;
            } else {
                Log::Warning(LogPixelCheck, "{Scene} is skipped: no TestContent cook at {Root}",
                             scene.name, options.sandboxHudCookRoot);
            }

            break;
        }

        const Result<void> rendered =
            sandboxHud
                ? RenderPixelRoot(allocator, renderer, icons, font, scene, options.sandboxHud,
                                  GameViewportDpiScale(scene.width, scene.height),
                                  SandboxHudPixelClear, rgba)
            : scene.font == PixelSceneFont::DistanceField
                ? RenderDistanceFieldScene(allocator, renderer, icons, toolFonts, scene, rgba)
                : RenderPixelScene(allocator, renderer, icons, font, scene, rgba);
        if (!rendered) {
            Log::Error(LogPixelCheck,
                       "{Scene} ({Backend} {Adapter}, {Lane}) could not be drawn ({Error})",
                       scene.name, options.backend, options.adapter, options.lane,
                       ErrorCodeName(rendered.Error()));
            passed = false;
            continue;
        }

        // 누수가 있으면 기준과 대조하지도, 기준을 쓰지도 않는다.
        if (!CheckPixelLeaks(allocator, scene, options, rgba.View())) {
            passed = false;
            continue;
        }

        if (!options.writeReference) {
            passed = CheckPixelScene(allocator, scene, referenceDirectory.View(), options,
                                     tolerance, rgba.View()) &&
                     passed;
            continue;
        }

        name.Clear();
        auto written = name.TryAppendFormat("{}.png", scene.name);
        if (written) {
            written = WritePixelPng(allocator, referenceDirectory.View(), name.View(), rgba.View(),
                                    scene.width, scene.height);
        }

        if (!written) {
            Log::Error(LogPixelCheck,
                       "The reference image of {Scene} could not be written ({Error})", scene.name,
                       ErrorCodeName(written.Error()));
            passed = false;
            continue;
        }

        Log::Info(LogPixelCheck,
                  "Wrote the reference image {Directory}/{Name} ({Backend} {Adapter}, "
                  "{Lane})",
                  referenceDirectory.View(), name.View(), options.backend, options.adapter,
                  options.lane);
    }

    return passed ? 0 : PixelCheckFailedExitCode;
}

} // namespace rocks::ui
