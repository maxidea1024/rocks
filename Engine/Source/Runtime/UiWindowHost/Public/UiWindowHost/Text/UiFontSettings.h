#pragma once

#include <Core/Result.h>
#include <TextLayout/FontDistanceFieldSettings.h>
#include <TextLayout/LineBreaks.h>

namespace rocks::config {
class ConfigContext;
} // namespace rocks::config

// ui.font.*·ui.text.* 글자 설정 변수다(Docs/Design/UiToolkit 49.2절 UO1b1·20장, Docs/Design/Font
// 6.5·11절).
// UiWindowHost 모듈의 RegisterSettings가 등록하고, 설정 문맥이 묶인 게임 스레드에서 읽는다.
// - ui.font.distance_field_enable(기본 true, UE UI.SlateSDFText.Enable): 거짓이면 모든 face가
//   비트맵이다.
// - ui.font.distance_field_mode(기본 Bitmap, UE UI.SlateSDFText.RasterizationMode): 거리장 설정을
//   켠 face의 방식이다(Bitmap·Msdf·Sdf·SdfApproximation 열거 변수 — 이름은 ASCII 대소문자를 가리지
//   않고, 모르는 이름은 설정 단계에서 거부된다. UE는 문자열을 받아 Warning 뒤 Bitmap이다
//   — 20.12절).
// - ui.font.distance_field_level(기본 2, UE UI.SlateSDFText.ResolutionLevel): 1 low·2 medium·3 high
//   해상도다.
// - ui.font.unload_face_data_on_flush(기본 true, UE Slate.UnloadFreeTypeDataOnFlush): 글리프
//   cache를 비울 때 앞 비움 뒤로 쓰지 않은 글꼴 face를 닫는다.
// - ui.font.async_lazy_load(기본 false, UE Slate.Font.AsyncLazyLoad): 늦게 읽는 글꼴 파일을
//   기다리지 않고 읽는다. 그동안 그 글꼴이 필요한 글은 비어 있다. 허락하는 호스트(게임)만
//   FontText::SetAsyncFaceLoading에 넘긴다.
// - ui.text.hangul_wrapping(기본 1, UE Localization.HangulTextWrappingMethod): 0이면 한글 음절
//   사이마다, 1이면 단어 단위로 줄을 나눈다. 다른 값은 UE처럼 1이다.
//
// 콘솔 명령 ui.font.flush_cache(UE Slate.FlushFontCache)와 ui.font.dump_cache_stats(UE
// Slate.DumpFontCacheStats)도 함께 등록한다. 프로세스의 모든 FontText가 다음 BeginFrame에서 글리프
// cache를 비우거나 내용을 로그로 남긴다.
//
// 사용 예(창 묶음이 창마다 그리기 앞에서 읽어 FontText에 넘긴다 — 값이 같으면 아무것도 하지
// 않는다):
//   windows.SetFontRasterPolicySource(
//       Delegate<text::FontRasterPolicy()>::CreateStatic(&ReadUiFontRasterPolicy));
//   windows.SetHangulWrappingSource(
//       Delegate<text::HangulWrapping()>::CreateStatic(&ReadUiHangulWrapping));
namespace rocks::ui {

// 위 변수와 명령을 모두 등록한다(모듈 RegisterSettings가 부르고, 설정 문맥을 직접 만드는 시험도
// 부른다). 같은 문맥에 다시 부르면 멱등이다.
ROCKS_UIWINDOWHOST_API Result<void> RegisterUiFontSettings(config::ConfigContext& context) noexcept;

// 거리장 세 변수를 정책으로 읽는다. 범위 밖 level은 그대로 담기고 ResolveFontFaceRaster가 UE처럼 1
// 이하는 low, 3 이상은 high로 고른다. 설정 문맥이 묶인 스레드에서만 부른다(아니면 Fatal — CVar::Get
// 계약).
ROCKS_UIWINDOWHOST_API text::FontRasterPolicy ReadUiFontRasterPolicy() noexcept;

// ui.font.unload_face_data_on_flush를 읽는다. 스레드 조건은 위와 같다.
ROCKS_UIWINDOWHOST_API bool ReadUiFontUnloadFacesOnFlush() noexcept;

// ui.font.async_lazy_load를 읽는다. 스레드 조건은 위와 같다.
ROCKS_UIWINDOWHOST_API bool ReadUiFontAsyncLazyLoad() noexcept;

// ui.text.hangul_wrapping을 읽는다. 스레드 조건은 위와 같다.
ROCKS_UIWINDOWHOST_API text::HangulWrapping ReadUiHangulWrapping() noexcept;

} // namespace rocks::ui
