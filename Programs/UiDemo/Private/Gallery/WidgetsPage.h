#pragma once

#include "EditorBasicsRows.h"
#include "GalleryGrid.h"
#include "NumericInputRows.h"

#include <Core/Memory/UniquePtr.h>
#include <UiFramework/Controls/ComboBox.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiRemoteImage/RemoteImageView.h>

// 위젯 탭이다(UE SStarshipGallery::ConstructWidgetGallery, 716–1400행). UE 순서로
// 버튼(Primary·기본· Simple), 체크 상자 세 상태, 그 밖의 기본 입력 위젯을 행마다 놓는다. 아직 UE
// 스타일이 아닌 위젯은 UW4b에서 바꾼다(Docs/Design/UiToolkit 9.1절 UW4).
namespace rocks::ui::gallery {

// "Text Input" 묶음의 견본이다(Docs/Design/UiToolkit 22.9절 — self-test가 초점·타자·오류 팝업·
// 스크롤 막대를 본다).
struct TextInputSamples {
    // 힌트 상자와 그 값 레이블(바뀐 값·확정 사유)이다.
    SharedPtr<EditableTextBox> box;
    SharedPtr<TextLabel> value;
    // 오류 표지·팝업 상자다.
    SharedPtr<EditableTextBox> error;
    // 긴 글이라 세로 스크롤 막대가 보이는 여러 줄 상자다.
    SharedPtr<EditableTextBox> multiLine;
};

// 체크 상자 형식 견본이다(23.3절 — self-test가 토글 바탕·라디오 묶음을 본다).
inline constexpr usize RadioSampleCount = 3;

struct CheckSamples {
    SharedPtr<CheckBox> toggle;
    SharedPtr<CheckBox> radios[RadioSampleCount];
};

// 같은 URL을 요청하는 두 뷰다. customImage는 쇼케이스 텍스처를 로딩 브러시로 사용한다.
struct WebImageSamples {
    SharedPtr<EditableTextBox> url;
    SharedPtr<Button> load;
    SharedPtr<Button> clear;
    SharedPtr<RemoteImageView> image;
    SharedPtr<RemoteImageView> customImage;
    SharedPtr<TextLabel> status;
};

// "Window Flash" 행이다(39.1절 — self-test가 제목 막대 반짝임을 본다).
struct WindowFlashSamples {
    SharedPtr<Button> flash;
    SharedPtr<Button> attention;
};

struct WidgetsPage {
    SharedPtr<Element> root;
    // self-test가 행의 활성 상태를 바꿔 본다.
    UniquePtr<GalleryGrid> grid;
    TextInputSamples textInput;
    CheckSamples checks;
    NumericInputSamples numeric;
    // "Combo Box" 행의 콤보다(23.7절 — self-test가 펼친 행 올림 바탕을 본다).
    SharedPtr<ComboBox> combo;
    // 에디터 기본 부품 행이다(31.8절 — self-test 250–257).
    EditorBasicsSamples editorBasics;
    WebImageSamples webImage;
    WindowFlashSamples windowFlash;
};

Result<WidgetsPage> BuildWidgetsPage(GalleryContext& context) noexcept;

} // namespace rocks::ui::gallery
