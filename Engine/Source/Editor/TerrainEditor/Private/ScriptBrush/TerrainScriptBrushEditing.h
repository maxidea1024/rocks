#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Mode/TerrainEditNotice.h"
#include "../Mode/TerrainEditRunner.h"

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectHandle.h>
#include <Terrain/Brushes/TerrainBrushTarget.h>

namespace rocks {

class TerrainToolTarget;
struct TerrainScriptBrushChange;

namespace editor {

class SelectionSet;

} // namespace editor

// 대상 지형의 스크립트 brush를 바꾸는 명령이다(Docs/Design/Terrain 18.10절 — UE Edit Layer
// Blueprint Brushes와 BlueprintBrush 도구). 도구와 패널과 메뉴가 쓴다.
//
// - 명령 하나가 레벨 undo 하나다. 실패하면 모두 되돌린다. 결과는 바뀌었는지다. 하지 못한 까닭은
//   Notice에 남고, 다음 명령이 지운다.
// - 잠긴 edit layer에는 brush를 더하거나, 옮기거나, 뗄 수 없다. 보임과 바꾸는 종류는 바꿀 수 있다
//   (UE).
// - brush는 대상 지형의 brush나 붙지 않은 brush의 Actor다. World가 여는 동안 부른다.
//
// 사용 예:
//   TerrainScriptBrushEditing& brushes = mode.ScriptBrushes();
//   const ObjectHandle made = brushes.Place(crater, hit.position);
//   brushes.SetVisible(made, false);
//
// 수명: 빌린 것이 모두 더 오래 산다. 게임 스레드 전용이다.
class TerrainScriptBrushEditing final {
public:
    TerrainScriptBrushEditing(TerrainToolTarget& target, editor::SelectionSet& selection,
                              TerrainEditRunner::Calls&& calls) noexcept;

    TerrainScriptBrushEditing(const TerrainScriptBrushEditing&) = delete;
    TerrainScriptBrushEditing& operator=(const TerrainScriptBrushEditing&) = delete;

    // type(추상이 아닌 TerrainBrush 파생)의 Actor를 location(World)에 만들어 고른 edit layer의 맨
    // 뒤에 붙이고, 그것만 선택한다. 지형의 주인과 같은 레벨이다. 결과는 새 brush고, 하지 못했으면
    // null이다. 만든 brush가 아무것도 바꾸지 않으면 되돌리고 알린다.
    ObjectHandle Place(TypeId type, const Vec3d& location) noexcept;
    // brush의 Actor를 하위 객체까지 복제해 같은 자리에 두고, 그 layer의 맨 뒤에 붙이고, 사본만
    // 선택한다. 결과는 사본이고, 하지 못했으면 null이다. 붙지 않은 brush의 사본은 붙지 않는다.
    ObjectHandle Duplicate(ObjectHandle brush) noexcept;

    // 붙지 않은 brush를 layer의 맨 뒤에 붙이고 그 layer를 고른다.
    bool Assign(ObjectHandle brush, const Guid& layer) noexcept;
    // brush를 layer의 맨 뒤로 옮기고 그 layer를 고른다.
    bool MoveToLayer(ObjectHandle brush, const Guid& layer) noexcept;
    // brush를 그 layer의 index번째로 옮긴다(빼고 다시 넣는다).
    bool Reorder(ObjectHandle brush, usize index) noexcept;
    // brush를 지형에서 뗀다. Actor는 남는다.
    bool Remove(ObjectHandle brush) noexcept;

    bool SetVisible(ObjectHandle brush, bool isVisible) noexcept;
    bool SetAffects(ObjectHandle brush, TerrainBrushTarget target, bool affects) noexcept;
    // 위의 둘을 brush의 지금 값과 반대로 부른다.
    bool ToggleVisible(ObjectHandle brush) noexcept;
    bool ToggleAffects(ObjectHandle brush, TerrainBrushTarget target) noexcept;
    // brush가 있는 edit layer에서 brush만 보이게 한다.
    bool ShowOnly(ObjectHandle brush) noexcept;

    // brush가 있는 layer를 다시 그리게 한다. 실패해 멈춘 것도 다시 한다. 저장할 것이 없어 undo에
    // 남지 않는다.
    void Update(ObjectHandle brush) noexcept;
    // 레벨에서 brush만 선택한다. 이미 그것만 선택했으면 아무 일도 없다.
    void Select(ObjectHandle brush) noexcept;

    // 마지막 명령을 하지 못한 까닭이다.
    const Optional<TerrainEditNotice>& Notice() const noexcept {
        return runner_.Notice();
    }
    void ForgetNotice() noexcept {
        runner_.ForgetNotice();
    }

private:
    // Place의 Transaction 안의 일이다. 아무것도 바꾸지 않는 brush면 changesNothing이 참이고
    // 실패다.
    Result<ObjectHandle> Spawn(TypeId type, const Vec3d& location, bool& changesNothing) noexcept;
    // Duplicate의 Transaction 안의 일이다.
    Result<ObjectHandle> Copy(ObjectHandle brush) noexcept;
    // "<지형>_<클래스>"에서 겹치지 않는 이름을 붙인다. 실패는 Warning이고 이름만 없다.
    void NameBrush(ObjectHandle brush, TypeId type) noexcept;

    // brush를 layer에 붙인다. 먼저 붙었던 layer도 잠겨 있으면 안 된다.
    bool BindTo(StringView title, ObjectHandle brush, const Guid& layer) noexcept;
    bool Write(StringView title, ObjectHandle brush,
               const TerrainScriptBrushChange& change) noexcept;

    // 명령을 시작한다. layer가 잠겼으면 알리고 거짓이다. 지형에 없는 layer는 잠기지 않은 것이다.
    bool Begin(const Guid& layer) noexcept;
    // layer에 brush를 더할 수 있는지다. 없으면 알리고 거짓이다.
    bool CheckAccepts(const Guid& layer) noexcept;
    bool CheckUnlocked(const Guid& layer) noexcept;
    // brush가 가리키는 edit layer다. 읽지 못하면 null이다.
    Guid LayerOf(ObjectHandle brush) const noexcept;
    ObjectHandle Owner() const noexcept;

    TerrainToolTarget& target_;
    editor::SelectionSet& selection_;
    TerrainEditRunner runner_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
