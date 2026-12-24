#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Mode/TerrainEditBlock.h"
#include "../Mode/TerrainEditNotice.h"
#include "../Mode/TerrainEditRunner.h"
#include "TerrainEditLayerAction.h"
#include "TerrainEditLayerAlphaDrag.h"
#include "TerrainEditLayerCheck.h"

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Delegate.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectHandle.h>
#include <Terrain/EditLayers/TerrainToolTargetType.h>
#include <Terrain/TerrainSettings.h>
#include <TerrainTools/World/TerrainEditLayerRefusal.h>

namespace rocks {

class TerrainChangeSink;
class TerrainEditLayerList;
class TerrainEditorWorldService;
class TerrainToolPreferences;
class TerrainToolTarget;
struct TerrainEditLayerEntry;

namespace editor {

class EditorLevelSession;

} // namespace editor

// 대상 지형의 edit layer를 바꾸는 명령이다(Docs/Design/Terrain 8.11.2절 — UE Edit Layers 패널).
// 패널과 메뉴가 쓴다.
//
// - 명령 하나가 레벨 undo 하나다. 실패하면 모두 되돌린다. 묻지 않는다(묻는 것은 화면이다).
// - 결과는 바뀌었는지다. 하지 못한 까닭은 Notice에 남고, 다음 명령이 지운다.
// - layer는 GUID다. 목록에 없으면 실패다.
// - 명령이 끝난 뒤 고르는 layer는 8.11.2절 테이블이다(TerrainToolTarget::EditLayer).
//
// 사용 예:
//   TerrainEditLayerEditing& layers = mode.EditLayers();
//   button->SetEnabled(layers.Check(TerrainEditLayerAction::Delete, layer).isAllowed);
//   layers.Delete(layer);
//
// 수명: 빌린 것이 모두 더 오래 산다. 게임 스레드 전용이다.
class TerrainEditLayerEditing final {
public:
    // 편집 모드에게 묻는 것이다.
    struct Queries {
        // 도구와 상관없이 레벨을 고칠 수 없는 까닭이다.
        Delegate<TerrainEditBlock()> block;
        // 지금 도구가 고치는 대상이다. 알파와 Clear가 다룬다.
        Delegate<TerrainToolTargetType()> target;
    };

    TerrainEditLayerEditing(TerrainToolTarget& target, const TerrainToolPreferences& preferences,
                            TerrainEditorWorldService& service, editor::EditorLevelSession& levels,
                            Queries&& queries, TerrainEditRunner::Calls&& calls) noexcept;

    TerrainEditLayerEditing(const TerrainEditLayerEditing&) = delete;
    TerrainEditLayerEditing& operator=(const TerrainEditLayerEditing&) = delete;

    // action을 layer에 지금 할 수 있는지와 툴팁의 글이다. Create와 CollapseAll은 layer를 보지
    // 않는다. Create는 layer의 수만 본다: 하나만 둘 수 있는 종류인지는 Create가 본다.
    TerrainEditLayerCheck Check(TerrainEditLayerAction action, const Guid& layer) const noexcept;

    // kind(TerrainEditLayer의 하위 클래스)의 layer를 맨 위에 만들고 고른다. 결과는 새 layer다. 하지
    // 못했으면 null이다.
    Guid Create(TypeId kind) noexcept;
    // 도구가 쓸 layer를 name으로 맨 위에 만든다(8.11.4절). 고른 layer는 그대로다.
    Guid CreateNamed(TypeId kind, Name name) noexcept;
    // layer를 지운다. 고른 layer였으면 바로 아래 layer를 고른다.
    bool Delete(const Guid& layer) noexcept;
    // layer를 target의 자리로 옮긴다. target은 원래 자리 쪽으로 밀린다.
    bool MoveTo(const Guid& layer, const Guid& target) noexcept {
        return Reorder(layer, target, true);
    }
    // MoveTo와 같지만 고른 layer는 그대로다.
    bool Place(const Guid& layer, const Guid& target) noexcept {
        return Reorder(layer, target, false);
    }
    // 앞뒤 빈칸을 뺀 text로 이름을 바꾼다. 지금 이름과 글자까지 같으면 아무 일도 없다.
    bool Rename(const Guid& layer, StringView text) noexcept;
    bool SetVisible(const Guid& layer, bool isVisible) noexcept;
    bool SetLocked(const Guid& layer, bool isLocked) noexcept;
    // 지금 대상의 알파를 바꾼다. 범위로 자른다. 유한하지 않은 값이면 아무 일도 없다.
    bool SetAlpha(const Guid& layer, float alpha) noexcept;
    bool ShowOnly(const Guid& layer) noexcept;
    bool ShowAll() noexcept;
    // layer에서 지금 대상의 자료를 모두 지운다.
    bool Clear(const Guid& layer) noexcept;
    // layer를 바로 아래 layer로 합친다.
    bool Collapse(const Guid& layer) noexcept;
    // 모두 맨 아래 layer로 합친다. 숨긴 layer의 자료는 버린다.
    bool CollapseAll() noexcept;

    // 지금 대상의 알파를 끌기 시작한다. 할 수 없으면 거짓이고, 그 끌기의 나머지 값은 버려진다.
    bool BeginAlpha(const Guid& layer) noexcept;
    void DragAlpha(float alpha) noexcept {
        alphaDrag_.Drag(alpha);
    }
    // 놓는다. 끄는 중이 아니면 아무 일도 없다. 결과는 값이 바뀌었는지다.
    bool EndAlpha() noexcept;
    // 끌기 전의 값으로 되돌린다. 끄는 중이 아니면 아무 일도 없다.
    void CancelAlpha() noexcept;
    bool IsDraggingAlpha() const noexcept {
        return alphaDrag_.IsActive();
    }
    // 레벨 기록부의 Transaction이 끝났다.
    void OnTransactionEnded(uint64 id) noexcept {
        alphaDrag_.OnTransactionEnded(id);
    }

    // text를 layer의 새 이름으로 쓸 수 없는 까닭의 글이다. 쓸 수 있으면 빈 글이다. 글자를 칠
    // 때마다 부른다.
    Text NameProblem(StringView text, const Guid& layer) const noexcept;

    // 마지막 명령을 하지 못한 까닭이다.
    const Optional<TerrainEditNotice>& Notice() const noexcept {
        return runner_.Notice();
    }
    void ForgetNotice() noexcept {
        runner_.ForgetNotice();
    }

    // 프로젝트 설정이다. 설정 문맥이 없으면 기본값이다.
    const TerrainSettings& Settings() const noexcept;

private:
    using Operation = Delegate<Result<bool>(TerrainChangeSink&)>;

    Guid CreateLayer(TypeId kind, const Optional<Name>& name, bool selects) noexcept;
    bool Reorder(const Guid& layer, const Guid& target, bool selects) noexcept;

    // 명령의 시작이다. 할 수 없으면 까닭을 남기고 거짓이다. title은 실패한 로그의 이름이다.
    bool Begin(StringView title, TerrainEditLayerAction action, const Guid& layer) noexcept;
    // 남은 spline 갱신을 마친다. 못 마치면 알리고 명령을 끝내고 거짓이다: 합친 뒤에는 옛 데이터를
    // 고칠 길이 없다(8.12.3절).
    bool FinishSplines(StringView title) noexcept;
    // operation을 undo 하나로 하고 명령을 끝낸다. 결과는 바뀌었는지다. 했으면 바뀐 것이 없어도
    // selected를 고른다(null 포인터나 null GUID면 그대로 둔다). selected는 operation 뒤에 읽는다.
    bool Finish(StringView title, const Operation& operation,
                const Guid* selected = nullptr) noexcept;
    // 명령을 끝내고 changed를 그대로 돌려준다.
    bool End(bool changed) noexcept;

    Result<TerrainEditLayerRefusal> Refusal(TerrainEditLayerAction action,
                                            const Guid& layer) const noexcept;
    Result<TerrainEditLayerRefusal> RenameRefusal(const Guid& layer) const noexcept;
    // 이미 있는 kind의 수를 넣은 까닭이다.
    Text KindExistsText(TypeId kind) const noexcept;
    // 목록을 새로 읽는다. 실패하면 빈 목록이다(까닭은 로그에 있다).
    void Read(TerrainEditLayerList& out) const noexcept;

    ObjectHandle Owner() const noexcept;

    TerrainToolTarget& target_;
    const TerrainToolPreferences& preferences_;
    TerrainEditorWorldService& service_;
    Queries queries_;
    TerrainEditRunner runner_;
    TerrainEditLayerAlphaDrag alphaDrag_;
    TerrainSettings defaults_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
