#pragma once

#include "PlacementCategory.h"
#include "PlacementItem.h"
#include "PlacementPreferences.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/String.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <EditorFramework/Menus/LevelEditorMenuContext.h>
#include <EditorFramework/Menus/MenuOwnerToken.h>
#include <Object/AssetId.h>

namespace rocks::ui {

class MenuBuilder;

} // namespace rocks::ui

namespace rocks::editor {

class LevelViewportTracker;
class MenuFillContext;
class MenuRegistry;

// Outliner 문맥 메뉴의 배치 묶음 이름이다(History 앞 — 36.3절 17).
inline constexpr StringView OutlinerPlaceActorsEntry = "PlaceActors";
inline constexpr StringView OutlinerPlaceActorsMenuName =
    "LevelEditor.Outliner.ContextMenu.PlaceActors";

// 배치 메뉴다(Docs/Design/RocksStrata 36.3절 17 — UE
// FPlacementModeModule의 AddQuickMenu Place Actors·Recent). 주 툴바 Add 메뉴에 동적 묶음
// `PlaceActors`(분류 하위 메뉴)·`Recent`(앞 5개)를, Outliner 문맥 메뉴에 `PlaceActors`(하위 메뉴
// "Place Actor")를 더한다. 묶음은 채우기 문맥의 LevelEditorMenuContext로 레벨·타입·설정·Tryout을
// 찾는다. 항목은 열린 레벨이 있고 Tryout 중이 아닐 때 켜지고, 누르면 그 레벨의 지금 viewport
// 앞(없으면 원점 — RocksStrata 37.12절 8)에 놓고(범위 "Create Actor") Recent 앞에 넣는다.
// 뷰포트에 끌어 놓은 에셋도 Recent 앞에 넣는다(36.3절 25). LevelEditor 모듈이 하나를 쥔다(남긴
// 이름 집합·배치 설정).
//
// 사용 예(모듈 Startup):
//   (void)placement.Register(shell->Menus(), menus);   // menus는 모듈 메뉴 소유자 토큰
//
// 수명: 등록한 묶음은 owner 토큰이 놓을 때 빠진다. 이 객체는 토큰보다 오래 산다(모듈 멤버 —
// 토큰보다 먼저 선언). 메뉴 항목 delegate는 이 객체와 문맥 값을 쥐므로 열린 메뉴는 이 객체보다
// 먼저 닫힌다(셸이 모듈보다 먼저 창을 닫는다). UI 스레드 전용이다.
class PlacementMenus final {
public:
    explicit PlacementMenus(Allocator& allocator) noexcept;

    PlacementMenus(const PlacementMenus&) = delete;
    PlacementMenus& operator=(const PlacementMenus&) = delete;

    // 세 동적 묶음을 owner로 더한다. 오류는 등록부의 것이다(실패하면 owner를 놓아 뺀다 — 부르는
    // 쪽 몫).
    Result<void> Register(MenuRegistry& registry, const MenuOwnerToken& owner) noexcept;

    // 배치할 수 있는지다(열린 레벨이 있고 Tryout 중이 아님 — 문맥에 Tryout이 없으면 없는 것으로
    // 본다).
    static bool CanPlace(const LevelEditorMenuContext& context) noexcept;

    // type Actor를 문맥의 편집 레벨 location(월드 cm)에 놓는다(OutlinerActions::PlaceActor — 지금
    // revision, 도구 이름 label, 문맥 Tryout 상태). 메뉴 동작과 Outliner self-check가 같은 길이다.
    // 타입을 읽지 못하면 Warning 뒤 빈 이름(Rejected·InvalidValue), 그 밖은 PlaceActor의 결과다.
    static CommandResult PlaceActor(Allocator& allocator, const LevelEditorMenuContext& context,
                                    TypeId type, const Vec3d& location) noexcept;

    // assetPath(논리 경로 — 기본 도형 `/Engine/BasicShapes/Cube`)의 메시로 type(StaticMeshActor)
    // Actor를 놓는다(36.3절 24 STD230 — OutlinerActions::PlaceAssetActors, label 바탕은 경로 마지막
    // 이름). 경로는 문맥 에셋 세션 색인으로 id로 푼다. 세션이 없거나 열리지 않았거나 경로를 풀지
    // 못하면 Warning 뒤 놓지 않는다(Rejected·InvalidValue — 빈 StaticMeshActor로 바꾸지 않는다).
    static CommandResult PlaceAsset(Allocator& allocator, const LevelEditorMenuContext& context,
                                    TypeId type, StringView assetPath,
                                    const Vec3d& location) noexcept;

    // id 에셋을 놓는다(36.3절 25 — 에셋 종류가 등록한 Actor와 필드, label 바탕은 지금 이름). 찾지
    // 못했거나 놓을 수 없는 종류면 Warning 뒤 놓지 않는다(Rejected·InvalidValue).
    static CommandResult PlaceAsset(Allocator& allocator, const LevelEditorMenuContext& context,
                                    AssetId id, const Vec3d& location) noexcept;

    // 끌어 놓은 에셋을 놓은 순서대로 Recent 앞에 넣는다(UE DropObjectsAtCoordinates →
    // AddToRecentlyPlaced — 마지막 것이 맨 앞이다). 기본 도형은 메뉴와 같은 경로로 적어 한 항목으로
    // 남는다. 실패는 Warning이다.
    void RememberDroppedAssets(const LevelEditorMenuContext& context,
                               Span<const AssetId> assets) noexcept;

    // 지금 보일 수 있는 최근 배치 항목 전부로 out을 덮어쓴다(앞이 최근 — 메뉴는 앞
    // PlacementRecentVisible개만 둔다). 문맥에 타입 등록부가 있어야 한다(없으면 NotReady).
    // 오류: PlacementCatalog::Collect와 같다.
    Result<void> RecentItems(const LevelEditorMenuContext& context,
                             Array<PlacementItem>& out) noexcept;

    // 메뉴 배치 위치를 정할 지금 viewport를 단다(37.12절 8 — null이면 원점). tracker는 이 객체보다
    // 오래 산다(모듈 멤버).
    void SetViewports(const LevelViewportTracker* tracker) noexcept {
        viewports_ = tracker;
    }

    // 메뉴 배치 위치다(지금 viewport가 있으면 그 카메라 앞 — LevelViewportPlacementLocation, 없으면
    // 원점).
    Vec3d PlacementLocation() const noexcept;

private:
    // PlaceActor와 같고, 읽은 도구 이름을 typeName에 남긴다(메뉴 동작이 Recent에 쓴다).
    static CommandResult PlaceNamed(Allocator& allocator, const LevelEditorMenuContext& context,
                                    TypeId type, const Vec3d& location, String& typeName) noexcept;
    Result<void> FillPlaceActors(ui::MenuBuilder& menu, const MenuFillContext& fill) noexcept;
    Result<void> FillRecent(ui::MenuBuilder& menu, const MenuFillContext& fill) noexcept;
    Result<void> FillOutliner(ui::MenuBuilder& menu, const MenuFillContext& fill) noexcept;
    // 비지 않은 분류마다 하위 메뉴를 둔다(Basic부터 All까지).
    Result<void> FillCategories(ui::MenuBuilder& menu,
                                const LevelEditorMenuContext& context) noexcept;
    Result<void> FillCategory(ui::MenuBuilder& menu, const LevelEditorMenuContext& context,
                              PlacementCategory category) noexcept;
    Result<void> AddItems(ui::MenuBuilder& menu, const LevelEditorMenuContext& context,
                          Span<const PlacementItem> items) noexcept;
    // 메뉴 항목 동작이다(실패는 Warning, 성공이면 Recent 앞에 넣는다 — assetId가 있으면 그 에셋,
    // asset이 있으면 그 경로, 없으면 타입과 도구 이름).
    void PlaceFromMenu(const LevelEditorMenuContext& context, TypeId type, StringView asset,
                       AssetId assetId) noexcept;
    // placed를 차례로 Recent 앞에 넣고 설정을 한 번 쓴다.
    void RememberPlaced(const LevelEditorMenuContext& context,
                        Span<const StringView> placed) noexcept;
    // 최근 배치 이름을 out 끝에 복사한다.
    Result<void> ReadRecent(const LevelEditorMenuContext& context, Array<String>& out) noexcept;
    // 문맥 설정에 배치 설정을 붙인다(붙었으면 참 — 부른 쪽이 Release한다).
    bool AttachSettings(const LevelEditorMenuContext& context) noexcept;

    Allocator& allocator_;
    // 지금 viewport다(null이면 원점에 놓는다).
    const LevelViewportTracker* viewports_ = nullptr;
    // 목록에서 빠진 이름 Info를 남긴 집합이다(모듈 수명 — 이름마다 한 번).
    Array<String> leftOut_;
    PlacementPreferences preferences_;
    // 문맥에 설정이 없음을 알렸는지다(한 번만 Info).
    bool settingsMissingNoted_ = false;
    // 설정에 붙지 못했다(설정 struct 미등록·다른 문맥 — 붙이기 Warning은 한 번, 그 뒤로는 메모리
    // 값만 쓴다).
    bool settingsUnavailable_ = false;
};

} // namespace rocks::editor
