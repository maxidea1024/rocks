#include "AudioTone.h"
#include "MicrophoneLoopback.h"
#include "SplashSelfTest.h"
#include "EngineHost.h"
#include "GraphicsSelfTest.h"

#include <Core/Guid.h>
#include <Core/Math/Rotator.h>
#include <Core/Text/NumberText.h>
#include <Launch/EntryPoint.h>
#include <Localization/TextContext.h>
#include <PlatformWindow/Window.h>
#include <Platform/Memory.h>
#include <stdio.h>

// Sandbox 진입점이다.
//   Sandbox [--self-test] [--gpu-validation]
//                                  창 없이 그래픽 backend·엔진 호스트 검사(종료 코드 0 = 통과).
//   Sandbox --engine-shader-self-test
//                                  장치마다 엔진 셰이더 SL0 GPU probe만
//                                  돈다(Docs/Design/EngineShaders 7.6절 — 반복 검증용,
//                                  --self-test에도 들어 있다)
//                                  --gpu-validation은 D3D12 장치를 GPU 기반 검증으로 만든다(UE
//                                  -gpuvalidation, 아주 느리다)
//   Sandbox --engine [--window] [--frames N] [--config <Engine.json5>] [--set=<target>=<value>]...
//                  [--trace=<목록>]... [--trace-file <path>]
//                                  엔진을 N 프레임(헤드리스 기본 60) 돌린다. --window는 창을 열고
//                                  키보드·마우스·게임패드 입력을 Pawn에 넘긴다(실제 시간,
//                                  --frames가 없으면 창을 닫을 때까지). 엔진 층 설정
//                                  파일(Engine/Config) 다음 설정 파일(Project 층 — "Settings"
//                                  섹션의 log.* 등), 그다음 --set(Session 층) 순으로 합친다.
//                                  --trace는 trace 채널·묶음을 켠다(TraceControl)
//                                  첫 Ctrl-C는 다음 프레임 경계에서 정상 종료한다(두 번째는 즉시
//                                  종료).
//                                  --request-termination-at-frame N은 시험용으로 N번째 프레임에서
//                                  같은 종료 요청 표시를 남긴다
//                                  --inject-key-at-frame N은 시험용으로 N번째 프레임에 입력 큐에
//                                  W 키 눌림을 넣는다
//                                  --resize-at-frame N은 시험용으로 N번째 프레임에 창 client
//                                  크기를 1000×600으로 바꾼다
//                                  --camera-path <rotate|fast|cut|cut-reference|atrium>는
//                                  시험용으로 장면 카메라를 제출 프레임 번호로
//                                  움직인다(Docs/Design/Renderer 29.9절 RS6d3 — TAA 시퀀스)
//                                  --graphics=<auto|d3d12|d3d11|vulkan|opengl>는 창 렌더 경로의
//                                  장치다(기본 auto — D3D12 → Vulkan → OpenGL ES),
//                                  --graphics-validation은 API 검증 계층을 켜고, --no-render는 렌더
//                                  없이 창만 연다 (Docs/Design/RenderBase 18.5절). 창 모드는 엔진이
//                                  설 때까지 시작 화면(스플래시)을 띄우고 --no-splash는 끈다
//                                  (Docs/Design/SplashScreen 4절)
//   Sandbox --shader-reload-self-test
//                                  장치마다 감시 재컴파일만 돈다(ShaderSystem 16.3절 SSD78 — 시험
//                                  루트 원문을 고쳐 쓰고 교체·픽셀·실패 유지·저장 → 교체 시간,
//                                  --self-test에도 들어 있다)
//   Sandbox --splash-self-test
//                                  실제 스플래시 창을 세 번 띄웠다 닫는다(Docs/Design/SplashScreen
//                                  14절 시험 10, 종료 코드 0 = 통과, 1 = 실패, 2 = 데스크톱·창
//                                  없음)
//   Sandbox --audio-tone [--seconds N]
//                                  기본 출력 장치로 440 Hz 시험음을 N초(기본 3, 최대 60) 재생하고
//                                  협상값·underrun을 남긴다(Docs/Design/AudioSystem 3.34.5절, 종료
//                                  코드 0 = 통과, 2 = 장치 없음)
//   Sandbox --microphone [--seconds N]
//                                  권한을 요청한 뒤 기본 마이크를 기본 출력으로 N초(기본 10, 최대
//                                  60) 재생하고 계수를 남긴다(헤드폰으로 — Docs/Design/AudioSystem
//                                  3.57.45.7절, 종료 코드 0 = PCM 받음, 1 = 실패, 2 = 마이크 없음)
//
// 진입점은 Launch 공통 실행 계층이다(Docs/Design/CrashHandlingAndLaunch.ko.md 16절). Launch가
// 명령줄을 UTF-8로 캡처하고 크래시 수집(덤프 도우미 포함)을 설치한다. 로그(Docs/Design/
// LoggingSystem.ko.md 5.1절): 자체 검사는 Launch 도구 로그(Sync LogSystem·stderr sink)이고, 엔진
// 실행은 LogHost가 설정으로 만든 LogSystem(기본 Async)을 stderr sink와 함께 설치한다(configure가
// --engine을 보고 도구 로그를 끈다). 자체 검사의 PASS/FAIL 줄은 시험 결과 출력이라 표준 출력
// printf로 남긴다.
namespace {

using rocks::Span;
using rocks::StringView;

int Usage() noexcept {
    fprintf(
        stderr,
        "usage: Sandbox [--self-test] [--gpu-validation] | --engine-shader-self-test | "
        "--cooked-shader-self-test | --texture-self-test | --shader-reload-self-test | "
        "--renderer-self-test | "
        "--splash-self-test | "
        "--audio-tone [--seconds N] | "
        "--microphone [--seconds N] | "
        "--engine [--window] [--frames N] "
        "[--graphics=auto|d3d12|d3d11|vulkan|opengl] [--graphics-validation] [--no-render] "
        "[--no-splash] [--preview-mesh <asset-id> [--preview-animation <clip-id> "
        "[--preview-walk <clip-id>]]] "
        "[--preview-scene <asset-id> x y z pitch yaw roll scale] [--preview-placement x y z "
        "pitch yaw roll scale] "
        "[--preview-companion <mesh-id> <clip-id|-> x y z pitch yaw roll scale start-seconds]... "
        "[--preview-focus-animation] "
        "[--capture <png> [--capture-frame N]] "
        "[--camera-path rotate|fast|cut|cut-reference|atrium|atrium-cast|portrait] "
        "[--config <file>] "
        "[--set=<target>=<value>]... [--trace=<channels>]... "
        "[--trace-file <path>]\n");
    return 2;
}

bool Is(StringView argument, const char* text) noexcept {
    return argument == StringView(text);
}

// 1 이상 10진 정수만 받는다.
bool ParseFrames(StringView text, rocks::uint64& frames) noexcept {
    rocks::uint64 value = 0;
    if (text.ByteCount() == 0) {
        return false;
    }

    for (rocks::usize index = 0; index < text.ByteCount(); ++index) {
        const char digit = text.Data()[index];
        if (digit < '0' || digit > '9' || value > 1000000000u) {
            return false;
        }

        value = value * 10 + static_cast<rocks::uint64>(digit - '0');
    }

    frames = value;
    return value != 0;
}

bool ReadPreviewId(Span<const StringView> arguments, rocks::usize& index,
                   rocks::Guid& id) noexcept {
    if (++index >= arguments.Size()) {
        return false;
    }

    auto parsed = rocks::TryParseGuid(arguments[index]);
    if (!parsed || parsed.Value() == rocks::Guid{}) {
        return false;
    }

    id = parsed.Value();
    return true;
}

bool ReadPreviewPlacement(Span<const StringView> arguments, rocks::usize& index,
                          rocks::Transform& placement) noexcept {
    double values[7]{};
    for (double& value : values) {
        if (++index >= arguments.Size()) {
            return false;
        }

        auto parsed = rocks::TryParseDouble(arguments[index]);
        if (!parsed || !rocks::math::IsFinite(parsed.Value())) {
            return false;
        }

        value = parsed.Value();
    }

    if (values[6] <= 0) {
        return false;
    }

    placement.translation = {values[0], values[1], values[2]};
    placement.rotation = rocks::Rotator<double>(values[3], values[4], values[5]).ToQuaternion();
    placement.scale = rocks::Vec3d(values[6], values[6], values[6]);
    return true;
}

bool ReadPreviewCompanion(Span<const StringView> arguments, rocks::usize& index,
                          sandbox::PreviewCompanion& companion) noexcept {
    rocks::Guid mesh;
    if (!ReadPreviewId(arguments, index, mesh) || index + 1 >= arguments.Size()) {
        return false;
    }

    rocks::Guid animation;
    if (Is(arguments[index + 1], "-")) {
        ++index;
    } else if (!ReadPreviewId(arguments, index, animation)) {
        return false;
    }

    if (!ReadPreviewPlacement(arguments, index, companion.placement) ||
        ++index >= arguments.Size()) {
        return false;
    }

    auto start = rocks::TryParseDouble(arguments[index]);
    if (!start || start.Value() < 0.0 ||
        !rocks::math::IsFinite(static_cast<float>(start.Value())) ||
        (animation == rocks::Guid{} && start.Value() != 0.0)) {
        return false;
    }

    companion.mesh = rocks::AssetId(mesh);
    companion.animation = rocks::AssetId(animation);
    companion.animationStartSeconds = static_cast<float>(start.Value());
    return true;
}

// 자체 검사(Launch 도구 로그가 설치된 상태)다. 도구 로그를 시작하지 못했어도 검사는 돈다(Warning
// 이상은 비상 경로로 stderr에 간다).
int RunSelfTest(rocks::Allocator& allocator, rocks::ModuleLoader& modules,
                bool gpuValidation) noexcept {
    const int graphics = sandbox::RunGraphicsSelfTest(allocator, modules, gpuValidation);
    const rocks::uint32 engine = sandbox::RunEngineHostSelfTest();
    return graphics == 0 && engine == 0 ? 0 : 1;
}

// 엔진 실행(--engine)이면 Launch 도구 로그를 쓰지 않고(LogHost가 설정으로 로그를 만든다), 첫
// Ctrl-C·Ctrl-Break·SIGINT·SIGTERM을 종료 요청 표시로 받는다(엔진 PumpEvents의 다리가 정상 종료로
// 잇는다. 두 번째 요청은 OS 기본 동작으로 바로 끝난다).
// 창을 쓰는 실행(--window, 창을 띄우는 자체 검사)은 창 시스템 메인 스레드 호스트를 건다(macOS는
// Cocoa run loop가 메인 스레드를 쓰고 본문은 게임 스레드에서 돈다 — Docs/Design/MacPlatform.ko.md
// 3절. 다른 플랫폼은 본문을 바로 부른다).
void Configure(Span<const StringView> arguments,
               rocks::launch::ApplicationSettings& settings) noexcept {
    bool engine = false;
    bool window = false;
    for (const StringView argument : arguments) {
        if (Is(argument, "--engine")) {
            engine = true;
            settings.toolLogging = rocks::launch::ToolLogging::None;
            settings.handleTerminationRequests = true;
        } else if (Is(argument, "--window")) {
            window = true;
        }
    }

    if (!engine || window) {
        settings.mainThreadHost = &rocks::platform::RunMainThreadHost;
    }
}

int Run(rocks::launch::ApplicationContext& context) noexcept {
    // 공급자를 걸지 않은 UI 호스트가 쓰는 프로세스 기본 해석 문맥 공급자다(Docs/Design/Localization
    // 9.2b절). LZ3에서 엔진 부트의 TextService로 바뀐다.
    rocks::SourceTextContextProvider textSource;
    const rocks::TextContextProviderScope textInstalled(&textSource);
    const Span<const StringView> arguments = context.Arguments();
    bool engine = false;
    sandbox::EngineHostOptions options;
    // --set·--trace 인자다(나온 순서). Launch 명령줄 저장소를 빌린다(프로세스 수명).
    constexpr rocks::usize MaxSettingArguments = 64;
    StringView settingArguments[MaxSettingArguments];
    rocks::usize settingCount = 0;
    bool gpuValidation = false;
    bool engineShaders = false;
    bool cookedShaders = false;
    bool textures = false;
    bool shaderReload = false;
    bool rendererPasses = false;
    bool framesGiven = false;
    bool audioTone = false;
    bool microphone = false;
    bool secondsGiven = false;
    bool splashSelfTest = false;
    rocks::uint64 toneSeconds = sandbox::DefaultAudioToneSeconds;
    for (rocks::usize index = 0; index < arguments.Size(); ++index) {
        const StringView argument = arguments[index];
        const bool hasValue = index + 1 < arguments.Size();
        if (Is(argument, "--self-test")) {
            continue;
        }

        if (Is(argument, "--engine")) {
            engine = true;
        } else if (Is(argument, "--splash-self-test")) {
            splashSelfTest = true;
        } else if (Is(argument, "--audio-tone")) {
            audioTone = true;
        } else if (Is(argument, "--microphone")) {
            microphone = true;
        } else if (Is(argument, "--seconds") && hasValue &&
                   ParseFrames(arguments[index + 1], toneSeconds) &&
                   toneSeconds <= sandbox::MaxAudioToneSeconds) {
            secondsGiven = true;
            ++index;
        } else if (Is(argument, "--engine-shader-self-test")) {
            engineShaders = true;
        } else if (Is(argument, "--cooked-shader-self-test")) {
            cookedShaders = true;
        } else if (Is(argument, "--texture-self-test")) {
            textures = true;
        } else if (Is(argument, "--shader-reload-self-test")) {
            shaderReload = true;
        } else if (Is(argument, "--renderer-self-test")) {
            rendererPasses = true;
        } else if (Is(argument, "--gpu-validation")) {
            gpuValidation = true;
        } else if (Is(argument, "--window")) {
            options.window = true;
        } else if (Is(argument, "--no-splash")) {
            options.noSplash = true;
        } else if (Is(argument, "--no-render")) {
            options.render = false;
        } else if (Is(argument, "--graphics-validation")) {
            options.graphicsValidation = true;
        } else if (argument.StartsWith("--graphics=", rocks::StringComparison::CaseSensitive)) {
            constexpr rocks::usize PrefixBytes = sizeof("--graphics=") - 1;
            const StringView name(argument.Data() + PrefixBytes,
                                  argument.ByteCount() - PrefixBytes);
            if (!sandbox::screen::ParseScreenBackend(name, options.graphics)) {
                return Usage();
            }
        } else if (Is(argument, "--frames") && hasValue &&
                   ParseFrames(arguments[index + 1], options.frames)) {
            framesGiven = true;
            ++index;
        } else if (Is(argument, "--preview-mesh") && hasValue) {
            auto id = rocks::TryParseGuid(arguments[++index]);
            if (!id || id.Value() == rocks::Guid{}) {
                return Usage();
            }

            options.previewMesh = id.Value();
        } else if ((Is(argument, "--preview-animation") || Is(argument, "--preview-walk")) &&
                   hasValue) {
            auto id = rocks::TryParseGuid(arguments[++index]);
            if (!id || id.Value() == rocks::Guid{}) {
                return Usage();
            }

            auto& clip =
                Is(argument, "--preview-walk") ? options.previewWalk : options.previewAnimation;
            clip = id.Value();
        } else if (Is(argument, "--preview-focus-animation")) {
            options.previewFocusAnimation = true;
        } else if (Is(argument, "--preview-companion")) {
            if (options.previewCompanionCount == sandbox::MaxPreviewCompanions ||
                !ReadPreviewCompanion(arguments, index,
                                      options.previewCompanions[options.previewCompanionCount])) {
                return Usage();
            }

            ++options.previewCompanionCount;
        } else if (Is(argument, "--preview-placement") || Is(argument, "--preview-scene")) {
            auto& placement = Is(argument, "--preview-scene") ? options.previewScenePlacement
                                                              : options.previewPlacement;
            if (Is(argument, "--preview-scene") &&
                !ReadPreviewId(arguments, index, options.previewScene)) {
                return Usage();
            }

            if (!ReadPreviewPlacement(arguments, index, placement)) {
                return Usage();
            }
        } else if (Is(argument, "--capture") && hasValue) {
            options.capturePath = arguments[++index].Data();
        } else if (Is(argument, "--capture-frame") && hasValue &&
                   ParseFrames(arguments[index + 1], options.captureFrame)) {
            ++index;
        } else if (Is(argument, "--config") && hasValue) {
            options.configPath = arguments[++index].Data();
        } else if (Is(argument, "--trace-file") && hasValue) {
            options.traceFile = arguments[++index].Data();
        } else if (Is(argument, "--request-termination-at-frame") && hasValue &&
                   ParseFrames(arguments[index + 1], options.requestTerminationAtFrame)) {
            ++index;
        } else if (Is(argument, "--inject-key-at-frame") && hasValue &&
                   ParseFrames(arguments[index + 1], options.injectKeyAtFrame)) {
            ++index;
        } else if (Is(argument, "--camera-path") && hasValue &&
                   sandbox::screen::ParseScreenCameraPath(arguments[index + 1],
                                                          options.cameraPath)) {
            ++index;
        } else if (Is(argument, "--resize-at-frame") && hasValue &&
                   ParseFrames(arguments[index + 1], options.resizeAtFrame)) {
            ++index;
        } else if ((argument.StartsWith("--set=", rocks::StringComparison::CaseSensitive) ||
                    argument.StartsWith("--trace=", rocks::StringComparison::CaseSensitive)) &&
                   settingCount < MaxSettingArguments) {
            settingArguments[settingCount++] = argument;
        } else {
            return Usage();
        }
    }

    // 창 모드는 --frames가 없으면 창을 닫을 때까지 돈다.
    if (options.window && !framesGiven) {
        options.frames = 0;
    }

    if ((options.previewAnimation != rocks::Guid{} && options.previewMesh == rocks::Guid{}) ||
        (options.previewWalk != rocks::Guid{} && options.previewAnimation == rocks::Guid{})) {
        return Usage();
    }

    if (options.cameraPath == sandbox::screen::ScreenCameraPath::AtriumCast &&
        (options.previewCompanionCount < sandbox::AtriumCastMinCompanions ||
         options.previewAnimation == rocks::Guid{} || options.previewScene == rocks::Guid{})) {
        return Usage();
    }

    if (options.previewFocusAnimation &&
        (options.cameraPath != sandbox::screen::ScreenCameraPath::AtriumCast ||
         options.previewCompanionCount <= sandbox::AtriumCastStandardCompanions)) {
        return Usage();
    }

    options.arguments = Span<const StringView>(settingArguments, settingCount);
    if (splashSelfTest) {
        return sandbox::RunSplashSelfTest(context.DefaultAllocator());
    }

    if (microphone) {
        // 0초는 PCM을 받을 틈이 없으므로 1초로 올린다.
        const rocks::uint64 seconds = !secondsGiven      ? sandbox::DefaultMicrophoneSeconds
                                      : toneSeconds == 0 ? 1
                                                         : toneSeconds;
        return sandbox::RunMicrophoneLoopback(context.DefaultAllocator(), context.Modules(),
                                              static_cast<rocks::uint32>(seconds));
    }

    if (audioTone) {
        return sandbox::RunAudioTone(context.DefaultAllocator(), context.Modules(),
                                     static_cast<rocks::uint32>(toneSeconds));
    }

    if (engineShaders || cookedShaders || textures || shaderReload || rendererPasses) {
        const sandbox::GraphicsSelfTestScope scope =
            engineShaders    ? sandbox::GraphicsSelfTestScope::EngineShaders
            : cookedShaders  ? sandbox::GraphicsSelfTestScope::CookedShaders
            : shaderReload   ? sandbox::GraphicsSelfTestScope::ShaderReload
            : rendererPasses ? sandbox::GraphicsSelfTestScope::Renderer
                             : sandbox::GraphicsSelfTestScope::Textures;
        return sandbox::RunGraphicsSelfTest(context.DefaultAllocator(), context.Modules(), false,
                                            scope);
    }

    return engine ? sandbox::RunEngineHost(context, options)
                  : RunSelfTest(context.DefaultAllocator(), context.Modules(), gpuValidation);
}

// Android APK를 런처에서 띄우면(Intent extra 없음) 창 모드 엔진을
// 돌린다(Docs/Design/AndroidPlatform.ko.md 6절). 액티비티가 끝날 때(onDestroy) 종료 요청 다리로
// 정상 종료한다.
constexpr StringView AndroidDefaultArguments[] = {"--engine", "--window"};

const rocks::launch::ApplicationDescription& Describe() noexcept {
    static constexpr rocks::launch::ApplicationDescription Description{
        .name = "Sandbox",
        .kind = rocks::launch::ApplicationKind::EngineHost,
        .settings = {.toolLogging = rocks::launch::ToolLogging::Stderr},
        .configure = &Configure,
        .run = &Run,
        .androidDefaultArguments = Span<const StringView>(AndroidDefaultArguments)};
    return Description;
}

} // namespace

ROCKS_IMPLEMENT_APPLICATION(Describe)
