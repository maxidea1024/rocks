#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {

struct TerrainAutoFillOptions;

namespace ui {

class CheckBox;
class CustomDialog;
class Element;
class TextShaper;

} // namespace ui

// 칠 layer의 layer info를 폴더에서 찾아 넣는 방식을 묻는 창이다(Docs/Design/Terrain 8.10.5절 — UE
// Auto-Fill Target Layer Assets).
//
// 사용 예:
//   auto dialog = SharedPtr<TerrainAutoFillDialog>::TryMake(allocator, allocator, shaper);
//   (void)dialog.Value()->Open(from, "/Game/Maps/Valley_sharedassets", false, Move(accept));
//
// 수명: 열린 창이 이 객체를 쥔다. 열지 못하면 바로 버려도 된다. UI 스레드 전용이다.
class TerrainAutoFillDialog final : public EnableSharedFromThis<TerrainAutoFillDialog> {
public:
    using AcceptCallback = Delegate<void(const TerrainAutoFillOptions&)>;

    TerrainAutoFillDialog(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~TerrainAutoFillDialog();

    TerrainAutoFillDialog(const TerrainAutoFillDialog&) = delete;
    TerrainAutoFillDialog& operator=(const TerrainAutoFillDialog&) = delete;

    // from이 붙은 창 위에 연다. 채우는 단추를 누르면 고른 방식으로 accept를 한 번 부른다.
    // 취소하거나 창을 닫으면 부르지 않는다. isNewTerrain이면 New 도구의 것이다: 빈 layer만 채우므로
    // 어느 layer인지 묻지 않고 채우는 단추가 하나다(8.10.6절). 한 번만 부른다. 오류: 창을 만들거나
    // 열지 못함(accept를 부르지 않는다).
    Result<void> Open(const ui::Element& from, StringView folder, bool isNewTerrain,
                      AcceptCallback&& accept) noexcept;

    // --- 시험용
    ui::CustomDialog* Dialog() const noexcept {
        return dialog_.Get();
    }
    ui::CheckBox* CreateCheck() const noexcept {
        return create_.Get();
    }

private:
    Result<SharedPtr<ui::Element>> MakeContent(StringView folder, bool isNewTerrain) noexcept;
    void Closed(int32 pressed) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::CustomDialog> dialog_;
    SharedPtr<ui::CheckBox> create_;
    AcceptCallback accept_;
    bool isNewTerrain_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
