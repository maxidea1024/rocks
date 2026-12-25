#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Localization/Text.h>

namespace rocks {

class Allocator;
class TerrainEditMode;

namespace editor {

class EditorModeManager;
class InspectorClassLayouts;

} // namespace editor

namespace ui {

class HorizontalStack;

} // namespace ui

// 고른 spline 점과 segment의 Inspector 맨 위에 "Terrain Spline" 줄을 더한다(Docs/Design/Terrain
// 8.12.6절 — UE FLandscapeSplineDetails): 주인 지형의 이름, 길을 따라 고르는 단추들, segment의
// 뒤집기. 지형 편집 모드의 Splines 도구가 켜져 있고 보이는 객체가 모두 도구가 고른 것일 때만
// 더한다. 그 밖에는 보통 속성만 보인다. 점과 segment를 함께 보이면 아무 줄도 없다: 두 클래스에
// 공통된 속성이 없어 Inspector가 비고, 클래스 배치도 부르지 않는다(UE도 같다).
//
// 사용 예(모듈의 Startup과 Shutdown):
//   details_ = SharedPtr<TerrainSplineDetails>::TryMake(allocator, allocator, modes).Value();
//   (void)details_->Register(inspector->ClassLayouts());
//   ...
//   details_->Unregister();
//
// 수명: modes와 등록부는 Unregister까지 산다. 단추는 이 객체를 약하게 잡으므로 보기가 더 오래
// 살아도 된다. UI 스레드 전용이다.
class TerrainSplineDetails final : public EnableSharedFromThis<TerrainSplineDetails> {
public:
    TerrainSplineDetails(Allocator& allocator, editor::EditorModeManager& modes) noexcept
        : allocator_(allocator), modes_(modes) {
    }

    ~TerrainSplineDetails() {
        Unregister();
    }

    TerrainSplineDetails(const TerrainSplineDetails&) = delete;
    TerrainSplineDetails& operator=(const TerrainSplineDetails&) = delete;

    // 점과 segment의 클래스 배치를 layouts에 등록한다. 오류: InspectorClassLayouts::Register의 것.
    // 실패하면 아무것도 등록하지 않은 상태다.
    Result<void> Register(editor::InspectorClassLayouts& layouts) noexcept;
    // 등록하지 않았으면 아무 일도 없다.
    void Unregister() noexcept;

private:
    using ElementResult = Result<SharedPtr<ui::Element>>;

    Result<void> Customize(editor::InspectorLayoutBuilder& layout) noexcept;
    // 보이는 segment들의 두 끝에 socket의 이름 목록을 붙인다(8.13.8절).
    Result<void> AddSocketChoices(editor::InspectorLayoutBuilder& layout) noexcept;
    // 켜진 지형 편집 모드다. 아니면 null이다.
    TerrainEditMode* FindMode() const noexcept;
    // 이 객체가 살아 있는 동안 make(*this, allocator)로 칸을 만드는 공장이다.
    template <typename Make>
    editor::InspectorRowFactory MakeFactory(Make make) noexcept;

    ElementResult MakeOwner(Allocator& allocator) const noexcept;
    ElementResult MakeSteps(Allocator& allocator, bool isSegment) noexcept;
    ElementResult MakeFlip(Allocator& allocator) noexcept;

    Allocator& allocator_;
    editor::EditorModeManager& modes_;
    editor::InspectorClassLayouts* layouts_ = nullptr;
    // 마지막으로 지은 보기의 것이다. 칸은 배치 바로 뒤와 다시 보일 때 만든다.
    editor::InspectorRowUi rowUi_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
