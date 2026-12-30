#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <TextLayout/FontTypes.h>

namespace rocks {
class ObjectRegistry;
} // namespace rocks

// 엔진 기본 글꼴 에셋(/Engine/Fonts)의 정의다(Docs/Design/Font 15.3절). engine-font-content 명령이
// 쓴다. typeface의 이름·순서·hinting·문자 구간은 ui::ToolFontSet::Layout()을 그대로 쓰고, 여기서는
// 에셋의 경로와 고정 id만 정한다. 도구 글꼴에서 빼는 것은 한글 보조(UE처럼 에디터 전용 — 게임의
// 한글은 대체 typeface가 받는다)와 시험용 이모지(마지막 수단)다.
namespace rocks::ui {

// FontFace 하나다. 원본 파일과 hinting의 짝으로 도구 글꼴의 face와 이어진다(VeryLight는 Light와
// 같은 파일이고 hinting만 다르다).
struct EngineFontFace {
    StringView path = {};
    AssetId id = {};
    // 원본 파일의 이름이다('/'로 시작한다 — 경로의 끝과 견준다).
    StringView fileName = {};
    text::FontHinting hinting = text::FontHinting::Default;
};

// 쓰는 FontFace들이다(정적 — 프로세스 수명).
ROCKS_UISAMPLECONTENT_API Span<const EngineFontFace> EngineFontFaces() noexcept;

// face의 원본 파일이다(엔진 폴더 기준). 도구 글꼴에 짝이 없으면 비어 있다.
ROCKS_UISAMPLECONTENT_API StringView EngineFontSourceFile(const EngineFontFace& face) noexcept;

// ICU 자료 파일이다(엔진 폴더 기준).
ROCKS_UISAMPLECONTENT_API StringView EngineTextLibraryDataFile() noexcept;

// font(열린 새 Font)에 엔진 기본 조합 글꼴을 짓는다. faces는 EngineFontFaces 순의 FontFace
// handle이다. 오류: faces의 수가 다르거나 빈 handle, 도구 글꼴에 정의하지 않은 face가 있음
// InvalidArgument, 이름 pool 없는 Registry NotReady, 할당·객체 생성 실패.
//
// 사용 예:
//   auto built = BuildEngineFont(objects, font, faces);
ROCKS_UISAMPLECONTENT_API Result<void> BuildEngineFont(ObjectRegistry& objects, ObjectHandle font,
                                                       Span<const ObjectHandle> faces) noexcept;

} // namespace rocks::ui
