#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/StringView.h>

namespace rocks::ui {

class FontText;
class UiRenderer;
class VectorImageAtlas;

// `--pixel-check`가 실패했을 때의 종료 코드다(Docs/Design/UiToolkit 49.4절 UO3a).
inline constexpr int PixelCheckFailedExitCode = 1;
// 저장소 루트 기준 기준 이미지 폴더다(`<장면 이름>.png`).
inline constexpr StringView PixelReferenceDirectory = "Programs/UiDemo/Content/PixelReference";
// 실패한 장면의 실제·차이 그림을 쓰는 폴더다(작업 폴더 기준).
inline constexpr StringView PixelCheckOutputDirectory = "Saved/UiDemo/PixelCheck";

struct PixelCheckOptions {
    // 비교 대신 기준 이미지를 쓴다(`--write-reference` — D3D11 WARP·Thread lane에서 쓰고 눈으로
    // 확인한다).
    bool writeReference = false;
    // 실패 로그·출력 파일 이름에 넣는 장치 backend 이름(graphics::BackendName)과 lane 이름이다.
    StringView backend;
    StringView lane;
};

// UV6 픽셀 비교를 한다(Docs/Design/UiToolkit 49.4절 UO3a — `UiDemo --pixel-check`). 장면 표
// (PixelScenes)의 장면마다 수동 시계 앱으로 배치해 오프스크린 타깃에 그리고(RecordAndCapture —
// 갤러리 스냅샷과 같은 길) 읽은 RGBA8을 기준 PNG와 대조한다. 기준이 없거나 크기가 다르거나 차이가
// 허용치(PixelCompare.h)를 넘으면 그 장면은 실패다: 장면·backend·lane·다른 화소 수·가장 큰 채널
// 차이·첫 위치를 Error로 남기고 `<출력 폴더>/<장면>-<backend>-<lane>-actual.png`·`-diff.png`를
// 쓴다. 모든 장면을 본 뒤 하나라도 실패했으면 PixelCheckFailedExitCode, 아니면 0이다.
// options.writeReference면 비교 대신 기준 PNG를 쓰고 쓴 경로를 Info로 남긴다(쓰기 실패는 실패).
// icons에는 데모 아이콘이 등록돼 있어야 하고 font는 초기화돼 있어야 한다(게임 lane에서 부른다).
int RunPixelCheck(Allocator& allocator, UiRenderer& renderer, VectorImageAtlas& icons,
                  FontText& font, const PixelCheckOptions& options) noexcept;

} // namespace rocks::ui
