#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Delegate.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Menus/MenuOwnerToken.h>
#include <Localization/Text.h>

namespace rocks {

class TerrainEditorWorldService;
class TerrainGrassBuilder;
class World;
struct TerrainGrassBuildSummary;

namespace editor {
class EditorModeManager;
class EditorNotifications;
class MenuRegistry;
struct PanelServices;
} // namespace editor

// 셸의 Build 메뉴에 붙는 지형 묶음이다(Docs/Design/Terrain 6.8.5절 — UE LevelEditorToolBar의
// "LevelEditorLandscape" 묶음). 지금은 "Build Grass Maps" 하나다.
//
// 사용 예(모듈 Startup):
//   if (auto added = buildMenu_.Register(shell->Menus(),
//                                        {.modes = &levelEditor->Modes(),
//                                         .service = service_.Get(),
//                                         .notifications = &shell->Notifications(),
//                                         .services = ... shell->Extensions().Services() ...},
//                                        context.Lease());
//       !added) {
//       return added;
//   }
class TerrainBuildMenu final {
public:
    // Build 메뉴 안 묶음과 항목의 이름이다. 다른 모듈이 이 앞뒤에 항목을 더할 수 있다.
    static constexpr StringView SectionName = "Terrain";
    static constexpr StringView GrassEntryName = "BuildGrassMaps";

    // 메뉴가 쓰는 것들이다. 모두 Reset까지 산다.
    struct Desc {
        const editor::EditorModeManager* modes = nullptr;
        TerrainEditorWorldService* service = nullptr;
        editor::EditorNotifications* notifications = nullptr;
        // 지금 셸의 재료다. 셸이 돌지 않으면 null을 준다.
        Delegate<const editor::PanelServices*()> services;
    };

    // 메뉴를 등록한다. 오류: 메뉴 등록부의 오류(더한 것은 모두 걷힌다).
    Result<void> Register(editor::MenuRegistry& menus, Desc&& desc, ModuleLease lease) noexcept;

    void Reset() noexcept {
        owner_.Reset();
    }

private:
    // 항목을 끄는 까닭이다.
    enum class OffReason : uint8 {
        None,
        NoLevel,
        Tryout,
        ReadOnly,
        NoRenderer,
        // 저장하지 않았거나 읽을 수 없는 머티리얼을 쓰는 component만 남았다.
        Materials,
        UpToDate
    };

    // 열린 레벨의 World다(없으면 null).
    World* OpenWorld() const noexcept;
    OffReason GrassOffReason() const noexcept;
    Text GrassToolTip() const noexcept;
    void BuildGrass() noexcept;
    // 만들지 못한 까닭을 로그에 남기고 알림을 띄운다.
    void ReportGrass(const TerrainGrassBuilder& builder,
                     const TerrainGrassBuildSummary& summary) noexcept;

    Desc desc_;
    editor::MenuOwnerToken owner_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
