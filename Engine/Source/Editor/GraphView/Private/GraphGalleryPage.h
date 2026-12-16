#pragma once

#include "GraphGallerySample.h"

#include <Core/Memory/SharedPtr.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class TextComboBox;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class EditorCommands;
class GraphCanvas;
struct PanelSelfCheckContext;

// 부품 갤러리의 "Node Graph" 쪽 내용이다(Docs/Design/NodeGraph 11.4절 NG5b3·NG5b4 GD-V37): 위 줄에
// 연결선 모양 고르기(Curve·Line)를 두고, 표본(GraphGallerySample)을 쥐어 그 모델·시각 등록표·진단을
// 캔버스 하나에 붙여 나머지를 채운다. 처음 배치에서 전체 보기다.
//
// 수명: 쪽이 표본(문서·등록표)을 쥐고 캔버스는 기반 Element 자식이라 쪽 멤버보다 늦게 부서지므로,
// 소멸자가 먼저 캔버스 모델을 놓는다. 소유 스레드 전용이다.
class GraphGalleryPage final : public ui::Element {
    ROCKS_UI_ELEMENT(GraphGalleryPage, ui::Element)

public:
    // lease는 표본 노드 종류 등록의 모듈 수명 표지다.
    GraphGalleryPage(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                     ModuleLease lease) noexcept;
    ~GraphGalleryPage() noexcept override;

    GraphGalleryPage(const GraphGalleryPage&) = delete;
    GraphGalleryPage& operator=(const GraphGalleryPage&) = delete;

    // 표본을 세우고 캔버스를 붙인다. 캔버스에 표본 조각 JSON 문맥(SetClipboard)과 commands의
    // Generic 셋 명령 목록(SetCommands — 11.4.8절 NG5f1)을 준다. commands가 null이거나 Generic 셋이
    // 없으면 Warning이고 편집 키 없이 돈다(셸 밖 시험). commands는 쪽보다 오래 산다. 한 번만
    // 부른다(AlreadyExists). 오류: 셰이퍼 없음 NotReady, 표본·캔버스·명령 목록 오류, 할당 실패.
    Result<void> Initialize(const EditorCommands* commands) noexcept;

    GraphCanvas* Canvas() const noexcept {
        return canvas_.Get();
    }

    // 캔버스 공유 참조다(쪽보다 오래 붙잡아 해제 순서를 보는 시험용).
    const SharedPtr<GraphCanvas>& CanvasRef() const noexcept {
        return canvas_;
    }

    const GraphGallerySample& Sample() const noexcept {
        return sample_;
    }

    // 연결선 모양 고르기다(진단·시험).
    ui::TextComboBox* WireShapeCombo() const noexcept {
        return wireShape_.Get();
    }

    // 셸 self-test(11.4절 NG5b3·NG5b4): 캡처가 있으면 GalleryNodeGraph.ppm(곡선)과
    // GalleryNodeGraphLine.ppm(꺾은선 — 고르기로 바꾼 뒤 되돌린다), GalleryNodeGraphMenu.ppm(노드
    // 생성 메뉴), GalleryNodeGraphPinMenu.ppm(핀 문맥 메뉴)을 남기고(창 그리기가 배치),
    // 없으면 배치를 한 번 강제한 뒤 캔버스가 있고 노드 Element 수가 표본 노드 수와 같고 연결선 표가
    // 표본 간선 수와 같다. 끝으로 메모리 클립보드로 선택 노드를 Duplicate해(노드 하나 늘고 새 노드
    // 선택·undo 하나) Undo로 되돌리고 선택·클립보드를 되돌린다(NG5f1). 이어 선택 없이 자동 배치를
    // 편집 하나로 하고(캡처가 있으면 전체 보기로 GalleryNodeGraphArranged.ppm) Undo로 되돌린 뒤
    // 보기·선택을 되돌린다(NG6a). 실패마다 Error다.
    bool SelfCheck(const PanelSelfCheckContext& context) noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    // 위 줄(연결선 모양 고르기와 위아래 여백) 높이다. 고르기가 없으면 0이다.
    float ToolbarHeight() const noexcept;
    // 표본 모델 문서의 노드 수다(모든 그래프 — 읽기 실패는 0).
    usize ModelNodeCount() const noexcept;
    // 고급 핀 화살표 줄을 실제 포인터 사건으로 확인한다(11.4.11절 ME0c — 펼침·undo 하나·캡처·
    // 되돌림). 창(Application)이 없으면 거짓이다.
    bool CheckAdvancedArrow(const PanelSelfCheckContext& context) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    GraphGallerySample sample_;
    SharedPtr<GraphCanvas> canvas_;
    SharedPtr<ui::TextComboBox> wireShape_;
    bool initialized_ = false;
};

} // namespace rocks::editor
