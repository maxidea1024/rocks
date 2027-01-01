#pragma once

#include "../Tools/FoliageToolKind.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Delegate.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Core/Text/StringView.h>
#include <FoliageTools/Search/FoliageInstanceKey.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class FoliageEditorMode;
class FoliageEditorPanel;
class FoliagePalettePane;
class FoliageVolumeSession;
struct FoliageToolType;
class World;

namespace editor {

class EditorViewportView;
class WorldDocument;
struct PanelSelfCheckContext;
struct PanelServices;

} // namespace editor

namespace ui {

enum class PointerEventType : uint8;

} // namespace ui

// 식생 모드의 셸 self-test다(Docs/Design/Foliage 11.14절 FL3a8 — EditorMode::SelfCheck). 바닥
// 위에서 메시를 끌어 놓아 타입을 만들고, 칠하고, 고르고, 옮기고, 지우고, 되돌리고, 볼륨에 숲을
// 심는다. 마우스와 키는
// 창으로 보낸다. 앞 단계가 남긴 것을 뒤 단계가 쓰므로 하나가 실패하면 그 뒤는 하지 않는다.
//
// 사용 예:
//   FoliageModeSelfCheck check(*this, view, context, services, world, document, *panel, volumes);
//   return check.Run();
//
// 모드와 패널은 Run이 끝날 때까지 산다. 도구와 붓과 팔레트의 보기는 돌려놓는다. 레벨에 남긴 것은
// 부른 쪽이 되돌리고, 만든 타입의 에셋은 남는다. UI 스레드 전용이다.
class FoliageModeSelfCheck {
public:
    FoliageModeSelfCheck(FoliageEditorMode& mode, editor::EditorViewportView& view,
                         const editor::PanelSelfCheckContext& context,
                         const editor::PanelServices& services, World& world,
                         editor::WorldDocument& document, FoliageEditorPanel& panel,
                         FoliageVolumeSession* volumes) noexcept;

    FoliageModeSelfCheck(const FoliageModeSelfCheck&) = delete;
    FoliageModeSelfCheck& operator=(const FoliageModeSelfCheck&) = delete;

    // 실패마다 Error를 남긴다. 모두 맞으면 참이다.
    bool Run() noexcept;

private:
    bool CheckEmptyPalette() noexcept;
    bool CheckNewType() noexcept;
    bool CheckPaint() noexcept;
    bool CheckSelect() noexcept;
    bool CheckMove() noexcept;
    // 바닥을 옮기면 식생이 따라가고, 되돌리기 하나로 함께 돌아온다.
    bool CheckGroundMove() noexcept;
    bool CheckDelete() noexcept;
    bool CheckLassoAndErase() noexcept;
    bool CheckScreens() noexcept;
    // 읽기 전용인 레벨에서는 칠해지지 않고 패널이 까닭을 말한다.
    bool CheckReadOnlyLevel() noexcept;
    // 볼륨을 놓아 숲을 심고, 볼륨과 함께 지운다(FoliageModeSelfCheckVolumes.cpp).
    bool CheckVolume() noexcept;
    // 그 타입을 심는 숲의 에셋을 만든다. 못 만들면 0이다.
    AssetId MakeForest() noexcept;
    // volume을 다시 뿌리고 걸린 시간을 로그에 남긴다. what은 볼륨의 크기다.
    bool Plant(ObjectHandle volume, StringView what) noexcept;
    // 시간을 재서 로그에 남긴다. 시간으로는 판정하지 않는다.
    bool MeasureLargeAmounts() noexcept;

    bool Expect(bool condition, StringView what) noexcept;
    bool Capture(StringView fileName) noexcept;
    bool Draw() noexcept;
    // 참이 될 때까지 프레임을 돌린다. 끝나지 않는 고장이면 거짓이다.
    bool DrawUntil(const Delegate<bool()>& isDone) noexcept;
    bool Send(ui::PointerEventType type, const Vec2d& pixel) noexcept;
    bool Undo() noexcept;
    bool Redo() noexcept;
    usize UndoCount() const noexcept;

    FoliagePalettePane* Palette() const noexcept;
    const FoliageToolType* Type() const noexcept;
    // 레벨에 놓인 수다.
    usize PlantCount() const noexcept;
    // 화면에 보이는 식생의 가운데다(월드 cm). 보이지 않으면 비었다.
    Optional<Vec3d> PlaceOf(const FoliageInstanceKey& plant) const noexcept;
    // 화면 가운데에 가장 가까운 식생의 자리(픽셀)다.
    Optional<Vec2d> NearestPlant() const noexcept;
    Vec2d Center() const noexcept;

    FoliageEditorMode& mode_;
    editor::EditorViewportView& view_;
    const editor::PanelSelfCheckContext& context_;
    const editor::PanelServices& services_;
    World& world_;
    editor::WorldDocument& document_;
    FoliageEditorPanel& panel_;
    // 볼륨을 다루는 창구다. 없으면 null이고 CheckVolume이 실패한다.
    FoliageVolumeSession* volumes_;
    // 끌어 놓아 만든 타입이다.
    AssetId type_{};
    bool isPassed_ = true;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
