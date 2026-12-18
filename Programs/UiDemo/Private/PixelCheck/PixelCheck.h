#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringView.h>
#include <TextLayout/CompositeFont.h>

namespace rocks::ui {

class Element;
class FontText;
class UiRenderer;
class VectorImageAtlas;

// `--pixel-check`가 실패했을 때의 종료 코드다(Docs/Design/UiToolkit 49.4절 UO3a).
inline constexpr int PixelCheckFailedExitCode = 1;
// 저장소 루트 기준 기준 이미지 폴더다(`<장면 이름>.png`).
inline constexpr StringView PixelReferenceDirectory = "Programs/UiDemo/Content/PixelReference";
// 실패한 장면의 실제·차이 그림을 쓰는 폴더다(작업 폴더 기준).
inline constexpr StringView PixelCheckOutputDirectory = "Saved/UiDemo/PixelCheck";
// 로그·출력 이름의 lane 이름이다.
inline constexpr StringView PixelCheckThreadLane = "Thread";
inline constexpr StringView PixelCheckInlineLane = "Inline";
// 기준 이미지를 쓰는 장치 backend다(소프트웨어 장치 — WARP, lane Thread와 함께).
inline constexpr StringView PixelReferenceBackend = "D3D11";
// 기준 장치와 같은 래스터(WARP)를 쓰는 backend다. 소프트웨어 장치면 기준 장치처럼 허용치 0으로
// 대조한다(PixelCompare.h).
inline constexpr StringView PixelReferenceSiblingBackend = "D3D12";

struct PixelCheckOptions {
    // 비교 대신 기준 이미지를 쓴다(`--write-reference`). 장치가 D3D11 소프트웨어(WARP)이고 lane이
    // Thread일 때만 쓴다 — 아니면 Error를 남기고 실패한다(다른 장치 결과로 기준을 덮지 않게).
    bool writeReference = false;
    // 장치 backend 이름(graphics::BackendName)·소프트웨어 장치인지·adapter 이름과 lane
    // 이름(PixelCheckThreadLane·PixelCheckInlineLane)이다. 실패 로그·출력 파일 이름에 넣는다.
    StringView backend;
    bool software = false;
    StringView adapter;
    StringView lane;
    // 장면 `SandboxHud`의 루트(TestContent 쿠킹 HUD — PixelSandboxHud.h, Docs/Design/UiToolkit/
    // 51-Ut5Completion/51.10-Ug6Design.ko.md UG6b 1항)다. null이면 sandboxHudCookRoot에 쿠킹이
    // 없다는 뜻이다: 대조는 Warning 뒤 그 장면만 건너뛰고, 기준 쓰기는 실패다.
    SharedPtr<Element> sandboxHud;
    StringView sandboxHudCookRoot;
    // 쿠킹은 있으나 읽지 못했다(낡은 쿠킹 — 원인은 로드가 Error로 남겼다). 그 장면만 실패로 세고
    // 다른 장면은 그대로 판정한다(51.10절 UG6b 1항, 개정 54).
    bool sandboxHudFailed = false;
};

// UV6 픽셀 비교를 한다(Docs/Design/UiToolkit 49.4절 UO3a–UO3c — `UiDemo --pixel-check`). 장면 테이블
// (PixelScenes)의 장면마다 수동 시계 앱으로 배치해 오프스크린 타깃에 그리고(RecordAndCapture —
// 갤러리 스냅샷과 같은 길) 읽은 RGBA8을 본다.
// - 표면 경로 장면(PixelSceneSurfaces::Require)은 표면 pass가 없으면 실패다.
// - 허용 영역 마스크가 있는 장면은 먼저 clip 누수를 센다(PixelMask — 마스크 밖·회전 경계 띠 밖
//   화소가 바탕색과 다르면 누수). 누수가 하나라도 있으면 그 장면은 실패다(기준 쓰기도 하지 않고
//   실제 그림과 누수 그림 `-leaks.png`를 쓴다).
// - 기준 PNG와 대조한다. 기준이 없거나 크기가 다르거나 차이가 허용치(PixelCompare.h)를 넘으면
//   실패다: 장면·backend·adapter·lane·다른 화소 수·가장 큰 색·알파 차이·첫 위치를 Error로 남기고
//   `<출력 폴더>/<장면>-<backend>-<lane>-actual.png`·`-diff.png`를 쓴다.
// 모든 장면을 본 뒤 하나라도 실패했으면 PixelCheckFailedExitCode, 아니면 0이다.
// options.writeReference면 대조 대신 기준 PNG를 쓰고 쓴 경로를 Info로 남긴다(쓰기 실패는 실패).
// icons에는 데모 아이콘이 등록돼 있어야 하고 font(도구 글꼴 장면)는 초기화돼 있어야 한다(게임
// lane에서 부른다). 거리장 글자 장면(UO3c)은 장면마다 toolFonts(ToolFontSet::Spec — 호출 동안
// 읽는다)로 새 거리장 견본 글꼴(DistanceFieldFont.h)을 만들어 쓰고(장면 결과가 앞 장면의 글리프
// cache에 기대지 않게), 거리장 그리기 명령이 없으면 그 장면은 실패다. 대조 허용치는 장치마다
// 다르다(소프트웨어 D3D11·D3D12는 0 — PixelCompare.h).
int RunPixelCheck(Allocator& allocator, UiRenderer& renderer, VectorImageAtlas& icons,
                  FontText& font, const text::CompositeFontSpec& toolFonts,
                  const PixelCheckOptions& options) noexcept;

} // namespace rocks::ui
