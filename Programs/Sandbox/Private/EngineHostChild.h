#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/StringView.h>
#include <RasterCodec/RasterDecode.h>
#include <Platform/Process.h>

namespace sandbox {

// 엔진 화면 검사가 자기 실행 파일을 자식으로 띄우고 결과를 읽는 도구다.
//
//   static char errorText[SelfTestOutputBytes];
//   const rocks::platform::ProcessArgument arguments[] = {{"--engine", 8}, {"--window", 8}};
//   const ChildRun child = RunChild(arguments, errorText, sizeof(errorText));
//   if (child.exited && child.code == 0) { child.stderrText를 본다. }

// 자식을 기다리는 상한이다. 멈춘 자식을 끊는 장치일 뿐이다. 다른 빌드가 함께 도는 기계에서는 멀쩡한
// 자식도 1분을 넘기므로 넉넉히 둔다.
inline constexpr rocks::uint32 SelfTestTimeoutMilliseconds = 300000;

// 자식 stderr를 모으는 버퍼 크기다.
inline constexpr rocks::usize SelfTestOutputBytes = 64 * 1024;

// 자식 실행 결과다.
struct ChildRun {
    // 이 플랫폼은 자식 프로세스를 띄울 수 없다(iOS — Docs/Design/IosPlatform.ko.md ND4).
    bool unsupported = false;
    bool exited = false;
    rocks::uint32 code = 0;
    // stderr가 버퍼보다 길어 뒤가 잘렸다. 뒤에 나오는 줄은 stderrText에 없을 수 있다.
    bool isTruncated = false;
    rocks::StringView stderrText;
};

// 자식 인자 수의 상한이다. RunChild가 더하는 둘의 자리를 포함한다.
inline constexpr rocks::usize MaxChildArguments = 64;

// 이 실행 파일을 arguments로 띄우고 끝나기를 기다린다. stderr는 errorText에 담는다. 자식의 창은 늘
// 숨긴다. 자체 검사가 도는 동안 사람이 쓰는 화면과 포커스를 빼앗지 않는다. 정한 프레임에
// 찍거나 카메라를 움직이는 실행이면 텍스처 스트리밍도 끈다(Docs/Design/TextureStreaming 5.9.2절).
ChildRun RunChild(rocks::Span<const rocks::platform::ProcessArgument> arguments, char* errorText,
                  rocks::usize errorCapacity) noexcept;

// 화면 검사가 기준으로 삼는 이 플랫폼의 backend다: Windows는 D3D12, macOS는 Metal, 그 밖은
// Vulkan이다.
// `--graphics`의 값과 같은 이름이다.
const char* MainScreenGraphics() noexcept;

// `--graphics=<MainScreenGraphics()>`다.
rocks::platform::ProcessArgument MainScreenGraphicsArgument() noexcept;

// 검사 목록은 Windows의 이름으로 적는다. "d3d12"는 이 플랫폼의 기준 backend로 바꾸고, 다른 것은
// Windows 에서만 그대로 돌려준다. 이 플랫폼에서 돌지 않는 것은 null이다.
const char* ListedScreenGraphics(const char* listed) noexcept;

// 목록의 backend로 돌지 않는 까닭이다(NOT RUN 줄에 적는다). 이 플랫폼에 없거나
// `--self-test-device`로 다른 장치를 골랐다. 돌아야 하면 null이다.
const char* ListedScreenSkipReason(const char* listed) noexcept;

// 기준 backend(MainScreenGraphics) 하나로만 도는 검사를 해도 되는가다. `--self-test-device`로 다른
// 장치를 골랐으면 "[NOT RUN] engine host: <what> (…)"을 찍고 거짓이다. 그런 검사는 맨 앞에서
// 부르고, 거짓이면 2(NOT RUN)를 돌려준다.
bool RunsOnMainScreenGraphics(const char* what) noexcept;

// 목록에 적은 실행을 이 플랫폼의 것으로 바꾼 것이다. 이름 앞의 backend도 함께 바뀐다.
struct ListedScreenRun {
    char name[64] = {};
    char graphics[32] = {};
    // 돌지 않는 까닭이다(ListedScreenSkipReason). 돌아야 하면 null이다.
    const char* skipReason = nullptr;
};

// name은 `<backend>` 또는 `<backend>-<까닭>`이고 graphics는 `--graphics=<backend>`다.
ListedScreenRun ResolveListedScreenRun(const char* name, const char* graphics) noexcept;

// path의 PNG를 RGBA8로 읽는다. 파일이 없거나 RGBA8이 아니면 거짓이다.
bool LoadPng(rocks::Allocator& allocator, const char* path,
             rocks::raster::DecodeResult& out) noexcept;

} // namespace sandbox
