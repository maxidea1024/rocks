#pragma once

#include "HomePictures.h"
#include "HomeTile.h"

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class MenuAnchor;
class TextLabel;
class TextShaper;
class TileView;

} // namespace rocks::ui

namespace rocks::editor {

class EditorNotifications;
class HomeTileSource;
class RecentProjects;
class ShellProjectSwitch;

// 홈 창의 최근 프로젝트 타일 목록이다(Docs/Design/RocksStrata 43.4.1절 6 — UE SProjectBrowser 최근
// 목록). 한 줄 TileView(111×162 고정, 스크롤 없음, 하나 고르기)와 빈 목록 안내 글이다.
// - 두 번 누르기·Enter는 고른 프로젝트를 연다(ShellProjectSwitch::SwitchTo). 없는 경로와 더 새
//   엔진으로 만든 프로젝트는 열지 않는다(더 새 버전은 Warning과 알림).
// - 방향키는 고르기를 옮기고 F5는 저장소를 다시 읽는다.
// - 오른쪽 누름은 그 타일을 고르고 메뉴(프로젝트 이름 머리 — Show in Explorer·Remove from List)를
//   연다.
// - 처음 고른 타일은 앞에 고른 경로, 없으면 첫 타일이다.
// 저장소 세대(RecentProjects::Generation)가 바뀌면 Update가 다시 읽는다.
//
// 수명: recent·projects·notifications·renderer는 본체보다 오래 산다(RunHome 수명). UI 스레드
// 전용이다.
class HomeTiles final : public ui::Element {
    ROCKS_UI_ELEMENT(HomeTiles, ui::Element)

public:
    HomeTiles(Allocator& allocator, SharedPtr<ui::TextShaper> shaper, RecentProjects& recent,
              ShellProjectSwitch& projects, EditorNotifications& notifications,
              ui::UiRenderer& renderer) noexcept;
    ~HomeTiles() noexcept override;

    // 목록·안내 글·메뉴 자리를 짓고 첫 Refresh를 한다. 오류: 두 번 부르면 AlreadyExists, 빈 shaper
    // InvalidArgument, 할당·셰이핑 오류.
    Result<void> Initialize() noexcept;

    // 저장소를 다시 읽어 타일을 다시 묶는다(경로 있음 여부·기술자 버전도 다시 본다). 고른 경로가
    // 남아 있으면 그것을, 없으면 첫 타일을 고른다.
    void Refresh() noexcept;
    // 저장소 세대가 바뀌었으면 Refresh한다(프레임마다 부른다).
    void Update() noexcept;

    usize Count() const noexcept {
        return entries_.Size();
    }

    // index 타일의 값이다. index < Count()여야 한다.
    HomeTile::Content TileContent(usize index) const noexcept;
    // index 타일의 툴팁이다(범위 밖이면 NotFound).
    Result<SharedPtr<ui::Element>> MakeToolTip(usize index) noexcept;

    bool IsMissing(usize index) const noexcept;
    bool IsNewer(usize index) const noexcept;
    // 기술자 엔진 주.부가 이 빌드와 같은지다("Current" 라벨).
    bool IsCurrentEngine(usize index) const noexcept;
    StringView PathOf(usize index) const noexcept;

    // 고른 타일 자리다(없으면 Count()).
    usize SelectedIndex() const noexcept;
    Result<void> Select(usize index) noexcept;

    bool CanOpenSelected() const noexcept;
    // 고른 프로젝트를 연다. 없는 경로는 아무것도 하지 않고, 더 새 엔진 프로젝트는 Warning과
    // 알림이다.
    void OpenSelected() noexcept;
    // 고른 항목을 목록에서 빼고 저장한다(저장 실패는 Warning).
    void RemoveSelected() noexcept;
    bool CanShowSelectedInFileManager() const noexcept;
    void ShowSelectedInFileManager() noexcept;

    // 문맥 메뉴를 고른 타일로 local 자리에 연다(self-test·오른쪽 누름).
    Result<void> OpenContextMenu(Vec2 local, uint32 user) noexcept;

    bool IsEmptyTextShown() const noexcept;

    const SharedPtr<ui::TextShaper>& Shaper() const noexcept {
        return shaper_;
    }

    ui::TileView* Tiles() const noexcept {
        return tiles_.Get();
    }

    ui::MenuAnchor* ContextMenu() const noexcept {
        return contextMenu_.Get();
    }

    // 지금 보이는 index 타일이다(목록이 만들지 않았으면 nullptr — self-test).
    const HomeTile* ShownTile(usize index) const noexcept;

    // 행 키와 항목 자리의 변환이다(키 0은 행 없음).
    static uint64 KeyOf(usize index) noexcept {
        return static_cast<uint64>(index) + 1;
    }

    static usize IndexOf(uint64 key) noexcept {
        return key == 0 ? NumericLimits<usize>::Max() : static_cast<usize>(key - 1);
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;

private:
    // 기술자 엔진 버전 상태다.
    enum class EngineMatch : uint8 {
        Unknown,
        Current,
        Older,
        Newer
    };

    struct Entry {
        explicit Entry(Allocator& allocator) noexcept : path(allocator), description(allocator) {
        }

        String path;
        String description;
        uint16 major = 0;
        uint16 minor = 0;
        EngineMatch match = EngineMatch::Unknown;
        bool missing = false;
    };

    Result<SharedPtr<ui::Element>> MakeMenu() noexcept;
    uint64 TileKeyAt(Vec2 window) const noexcept;
    // 항목의 썸네일 파일을 다시 본다.
    void RefreshPictures() noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    RecentProjects& recent_;
    ShellProjectSwitch& projects_;
    EditorNotifications& notifications_;
    // 항목의 썸네일이다(43.4.5절 5).
    HomePictures pictures_;
    Array<Entry> entries_;
    SharedPtr<HomeTileSource> source_;
    SharedPtr<ui::TileView> tiles_;
    SharedPtr<ui::TextLabel> emptyText_;
    SharedPtr<ui::MenuAnchor> contextMenu_;
    uint64 generation_ = 0;
    bool initialized_ = false;
};

} // namespace rocks::editor
