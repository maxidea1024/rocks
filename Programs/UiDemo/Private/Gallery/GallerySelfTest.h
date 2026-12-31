#pragma once

#include "GalleryWindow.h"

// 갤러리 입력 self-test다(Docs/Design/UiToolkit 16.8절). 요소의 실제 배치 위치를 읽어 누른다:
// 탭 전환, 활성 체크 상자로 행 비활성(비활성 brush·알파), 단순 버튼 올림 전경색, 배치 탭 도킹
// 영역의 탭 끌어 놓기, Text Input 묶음(오류 팝업·여러 줄 스크롤 막대·상자 초점·caret·타자·확정 —
// 22.9절), 체크 상자 형식(토글 바탕·라디오 묶음 — 23.3절). 성공이면 0, 실패면 단계 번호(40–63)다.
// materials는 갤러리 콘텐츠(쿠킹이 없으면 null)다. 있으면 시험 Application에 그 해석기를 달아 에셋
// brush 줄이 실제 창처럼 그리고, 글꼴 에셋 견본도 본다(41.16절 10항, Docs/Design/Font 14.7절).
// icons는 실제 창과 같은 벡터 이미지 resolver다(유리 모양 이미지는 resolver 없이 그리면 오류다 —
// Docs/Design/UiToolkit 43.8절 4).
namespace rocks::ui::gallery {

class GalleryMaterials;

int VerifyGallery(Allocator& allocator, GalleryWindow& gallery, const SharedPtr<DockManager>& area,
                  GalleryMaterials* materials, VectorImageResolver& icons) noexcept;

} // namespace rocks::ui::gallery
