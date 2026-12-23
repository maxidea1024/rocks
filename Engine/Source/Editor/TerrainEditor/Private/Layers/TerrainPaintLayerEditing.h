#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Mode/TerrainEditBlock.h"
#include "../Mode/TerrainEditNotice.h"
#include "../Tools/TerrainToolTransaction.h"
#include "TerrainAutoFillOptions.h"
#include "TerrainMaterialLayers.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <TerrainTools/World/TerrainEditLayerClearTargets.h>
#include <TerrainTools/World/TerrainTargetLayerOrdering.h>
#include <TerrainTools/World/TerrainTargetLayerRefusal.h>

namespace rocks {

class TerrainEditorWorldService;
class TerrainLayerInfoAssets;
class TerrainToolDocument;
class TerrainToolPreferences;
class TerrainToolTarget;
struct TerrainInfoLayer;

namespace editor {

class EditorAssetSession;
class EditorLevelSession;

} // namespace editor

// 대상 지형의 칠 layer 목록을 바꾸는 명령이다(Docs/Design/Terrain 8.10.4절 — UE Target Layers
// 목록). 패널과 메뉴가 쓴다.
//
// - 명령 하나가 레벨 undo 하나다. 실패하면 모두 되돌린다. 만든 layer info 에셋은 남는다(에셋
//   기록에서 되돌린다).
// - 결과는 바뀌었는지다. 하지 못한 까닭은 Notice에 남고, 다음 명령이 지운다.
// - 이름(layer)은 대상 지형의 목록에 있는 World의 이름이다. 목록에 없으면 실패다.
//
// 사용 예:
//   if (TerrainPaintLayerEditing& layers = mode.PaintLayers(); layers.Add()) {
//       layers.CreateLayerInfo(mode.PaintLayer());
//   }
//
// 수명: 빌린 것이 모두 더 오래 산다. 게임 스레드 전용이다.
class TerrainPaintLayerEditing final {
public:
    // 명령을 시작하고 끝내는 쪽(편집 모드)이다.
    struct Calls {
        // 하던 누름을 끝낸다. 결과는 지금 편집할 수 없는 까닭이다. None이 아니면 명령은 그 까닭을
        // 알리고 아무 일도 하지 않는다.
        Delegate<TerrainEditBlock()> begin;
        // 명령이 끝났다. 화면을 다시 그린다.
        Delegate<void()> end;
    };

    // assets와 levels는 null일 수 있다(시험). 그러면 layer info를 만들거나 찾는 명령이 실패한다.
    TerrainPaintLayerEditing(TerrainToolTarget& target, const TerrainToolDocument& document,
                             const TerrainToolPreferences& preferences,
                             TerrainEditorWorldService& service, editor::EditorAssetSession* assets,
                             const editor::EditorLevelSession* levels, Calls&& calls) noexcept;

    TerrainPaintLayerEditing(const TerrainPaintLayerEditing&) = delete;
    TerrainPaintLayerEditing& operator=(const TerrainPaintLayerEditing&) = delete;

    // `Layer_<수>`를 더하고 칠할 layer로 고른다.
    bool Add() noexcept;
    // 지형과 component가 쓰는 머티리얼의 칠 layer 가운데 목록에 없는 것을 더한다.
    bool AddFromMaterials() noexcept;
    // AddFromMaterials가 더할 이름을 out에 담는다(앞 내용은 지운다). 읽지 못한 머티리얼은 Warning을
    // 남기고 건너뛴다. 오류: 할당 실패.
    Result<void> CollectMaterialNames(Array<Name>& out) noexcept;
    // 폴더에서 찾은 layer info를 넣는다. 지워진 에셋을 가리키는 layer는 빈 것으로 본다. 에셋을 모두
    // 찾고 만든 뒤에 목록을 바꾼다. 한 layer가 거부되어도 나머지는 채운다.
    bool AutoFill(const TerrainAutoFillOptions& options) noexcept;
    // 이름을 바꾸고 layer info를 떼어 낸다(대소문자만 바꾸면 떼지 않는다). 칠할 layer였으면 새
    // 이름을 따른다.
    bool Rename(Name layer, StringView newName) noexcept;
    // 고른 edit layer에서 layer의 weight를 모두 255로, 또는 모두 지운다.
    bool Fill(Name layer) noexcept;
    bool Clear(Name layer) noexcept;
    // layer info를 바꾼다. 에셋 안의 이름이 layer와 다르면 거부한다. null이면 떼고 그 칠을 지운다.
    bool Assign(Name layer, const AssetId& layerInfo) noexcept;
    // layer info가 없거나 그 에셋이 지워진 layer에 새 에셋을 만들어 넣는다. 지워진 것으로 칠한 값은
    // 새 에셋으로 옮긴다. 결과는 만든 에셋이고, 하지 못했으면
    // null이다.
    AssetId CreateLayerInfo(Name layer) noexcept;
    // path에 새 layer info를 만들어 넣는다(사람이 고른 경로다). 이미 쓰는 경로면 실패를 알린다.
    // path가 비면 CreateLayerInfo와 같다.
    AssetId CreateLayerInfoAt(Name layer, StringView path) noexcept;
    // 고른 edit layer에서 layer를 빼기로 섞을지다. 숨기거나 잠근 edit layer도 바꾼다(UE).
    bool SetSubtractive(Name layer, bool isSubtractive) noexcept;
    // 고른 edit layer의 높이나 구멍을 모두 지운다.
    bool ClearHeights() noexcept;
    bool ClearHoles() noexcept;
    // 목록을 보이는 차례를 바꾼다. shown은 지금 보이는 차례(TerrainLayerList::Order)다. Custom을
    // 처음 고르면 그것이 저장된다.
    bool SetOrder(TerrainTargetLayerOrder order, bool isDescending,
                  Span<const Name> shown) noexcept;
    // shown에서 layer를 target의 자리로 옮긴 차례를 저장하고 Custom으로 바꾼다.
    bool MoveLayer(Name layer, Name target, Span<const Name> shown) noexcept;
    // 목록에서 빼고 모든 edit layer에서 그 칠을 지운다. 묻지 않는다.
    bool Remove(Name layer) noexcept;

    // 새 이름으로 쓸 수 없는 까닭의 글이다. 쓸 수 있으면 빈 글이다. current는 이름을 바꾸는
    // layer다. 글자를 칠 때마다 부른다.
    Text NameProblem(StringView name, Name current) const noexcept;
    // 고른 edit layer에서 Fill을 할 수 없는 까닭이다. 할 수 있으면 None이다. 지워진 layer info는
    // 없는 것이다.
    TerrainEditBlock FillBlock(Name layer) const noexcept;
    // 고른 edit layer에서 Clear를 할 수 없는 까닭이다. 지워진 layer info의 칠도 지울 수 있다.
    // layer가 빈 이름이면 edit layer만 본다(ClearHeights, ClearHoles).
    TerrainEditBlock ClearBlock(Name layer) const noexcept;
    // 지형과 component의 머티리얼이 쓰는 칠 layer다.
    TerrainMaterialLayers& MaterialLayers() noexcept {
        return materialLayers_;
    }
    // layer info를 찾고 만드는 폴더를 out에 담는다. 오류: 열린 레벨이 없으면 NotFound, 설정을 읽지
    // 못한 오류, 할당 실패.
    Result<void> ReadFolder(String& out) const noexcept;

    // 마지막 명령을 하지 못한 까닭이다.
    const Optional<TerrainEditNotice>& Notice() const noexcept {
        return notice_;
    }
    void ForgetNotice() noexcept {
        notice_ = {};
    }

private:
    // 명령 하나의 시작이다. 할 수 없으면 거짓이고 까닭이 Notice에 남는다.
    bool Begin() noexcept;
    // 명령을 끝내고 changed를 그대로 돌려준다.
    bool End(bool changed) noexcept;
    // edit를 Transaction 하나로 한다. 실패하면 되돌리고 알린다.
    bool Run(StringView title, const TerrainToolTransaction::Edit& edit) noexcept;
    // layer의 layer info를 바꾸는 Transaction이다.
    bool RunAssign(StringView title, Name layer, const AssetId& layerInfo) noexcept;
    // 새 에셋을 만들어 layer에 넣는다. path가 비면 정한 폴더의 첫 빈 이름이다.
    AssetId RunCreateInfo(Name layer, StringView path) noexcept;
    // 고른 edit layer의 targets를 지운다.
    bool RunClear(TerrainEditLayerClearTargets targets) noexcept;
    // "Clear Edit Layer <이름> Data"다.
    void AppendClearTitle(StringBuilderBase& out) const noexcept;
    // 보이는 차례를 바꾸는 Transaction이다.
    bool RunOrdering(StringView title, const TerrainTargetLayerOrdering& ordering) noexcept;
    // 고른 edit layer에서 layer를 채우거나 비운다.
    bool RunWeights(StringView title, Name layer, bool isFill) noexcept;

    // 하지 못했다고 알리고 거짓을 돌려준다.
    bool Refuse(Text&& message) noexcept;
    bool Fail(StringView what, ErrorCode error, Text&& message) noexcept;

    // 대상 지형의 주인이다. 없으면 null이다.
    ObjectHandle Owner() const noexcept;
    // layer의 layer info를 쓸 수 없는 까닭이다. canBeDeleted면 에셋이 지워져도 된다.
    TerrainEditBlock InfoBlock(const TerrainInfoLayer* layer, bool canBeDeleted) const noexcept;
    // 목록의 layer다. 구멍 layer와 없는 이름은 null이다.
    const TerrainInfoLayer* Find(Name layer) const noexcept;
    // layer에 새 layer info를 만들어도 되는지다. 오류: 목록에 없으면 NotFound, 이미 있으면
    // AlreadyExists. 에셋 세션이 열려 있어야 한다.
    Result<void> CheckNoInfo(Name layer) const noexcept;
    // World 이름의 글자를 out에 담는다.
    Result<void> ReadName(Name name, String& out) const noexcept;
    // layer의 에셋을 찾고, createsMissing이면 없는 것을 만든다. 없으면 null이다.
    Result<AssetId> Prepare(const TerrainLayerInfoAssets& assets, Name layer, StringView folder,
                            bool createsMissing) const noexcept;

    TerrainToolTarget& target_;
    const TerrainToolDocument& document_;
    const TerrainToolPreferences& preferences_;
    editor::EditorAssetSession* assets_;
    const editor::EditorLevelSession* levels_;
    TerrainMaterialLayers materialLayers_;
    Calls calls_;
    Optional<TerrainEditNotice> notice_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
