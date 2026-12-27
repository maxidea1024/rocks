#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Mode/TerrainEditNotice.h"
#include "TerrainMaterialLayers.h"
#include "TerrainNewLayer.h"

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Error.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>

namespace rocks {

class TerrainEditorWorldService;
class TerrainPaintLayerEditing;
class TerrainToolDocument;
class TerrainToolPreferences;
class TerrainToolTarget;
struct TerrainLayerEntry;

namespace editor {

class EditorAssetSession;

} // namespace editor

// New 도구의 칠 layer 줄을 읽고 바꾼다(Docs/Design/Terrain 8.10.6절 TN8e3 — UE
// NewLandscape_Layers). 줄은 고른 머티리얼의 칠 layer마다 하나이고, 값은 도구 문서에 이름으로
// 남는다. 구멍 layer는 줄이 아니다.
//
// - 명령 하나가 도구 문서의 undo 하나다. 만든 layer info 에셋은 undo해도 남는다(에셋 기록에서
//   되돌린다).
// - 결과는 바뀌었는지다. 하지 못한 까닭은 Notice에 남고, 다음 명령이 지운다.
// - layer는 줄의 이름(TerrainNewLayer::text)이다. 줄에 없으면 실패다.
//
// 사용 예:
//   TerrainNewLayerEditing& layers = mode.NewLayers();
//   (void)layers.AutoFill(true);
//   Array<TerrainNewLayer> rows(allocator);
//   if (auto read = layers.Collect(rows); !read) { ... }
//
// 수명: 빌린 것이 모두 더 오래 산다. 게임 스레드 전용이다.
class TerrainNewLayerEditing final {
public:
    // assets는 null일 수 있다(시험). 그러면 layer info를 만들거나 찾는 명령이 실패한다. folder는
    // 새 layer info의 폴더를 준다. onEnded는 명령이 끝날 때마다 불린다.
    TerrainNewLayerEditing(const TerrainToolTarget& target, TerrainToolDocument& document,
                           const TerrainToolPreferences& preferences,
                           TerrainEditorWorldService& service, editor::EditorAssetSession* assets,
                           const TerrainPaintLayerEditing& folder,
                           Delegate<void()>&& onEnded) noexcept;

    TerrainNewLayerEditing(const TerrainNewLayerEditing&) = delete;
    TerrainNewLayerEditing& operator=(const TerrainNewLayerEditing&) = delete;

    // 지금 머티리얼의 줄을 out에 담는다(앞 내용은 지운다). 머티리얼이 없거나 읽지 못하면(Warning)
    // 비어 있다. 오류: 할당 실패, 도구 설정이나 이름을 읽지 못한 오류. 오류면 out은 비어 있다.
    Result<void> Collect(Array<TerrainNewLayer>& out) noexcept;
    // 줄의 layer info에서 그림이 보일 값을 out에 채운다. 오류: 할당 실패, 도구 설정을 읽지 못한
    // 오류.
    Result<void> ReadEntry(const TerrainNewLayer& layer, TerrainLayerEntry& out) const noexcept;

    // layer info를 바꾼다. null이면 비운다. 에셋 안의 이름이 layer와 다르거나 다른 줄이 쓰는
    // 에셋이면 거부한다.
    bool Assign(StringView layer, const AssetId& layerInfo) noexcept;
    // asset 안의 이름이 layer와 같은지다. 읽지 못하면 거짓이다.
    bool CanAssign(StringView layer, const AssetId& asset) const noexcept;
    // path에 새 layer info를 만들어 넣는다. 이미 layer info가 있는 줄이면 실패다. 결과는 만든
    // 에셋이고, 하지 못했으면 null이다.
    AssetId CreateLayerInfoAt(StringView layer, StringView path) noexcept;
    // 비어 있는 줄에 폴더에서 찾은 layer info를 넣는다. createsMissing이면 없는 것을 만든다. 한
    // 줄이 실패해도 나머지는 채운다.
    bool AutoFill(bool createsMissing) noexcept;
    // 함께 가져올 weight 파일을 바꾼다. 빈 글이면 비운다.
    bool SetFile(StringView layer, StringView file) noexcept;
    // layer info나 파일을 정했는지다.
    bool HasValue(StringView layer) const noexcept;
    // 줄의 값을 모두 비운다.
    bool Reset(StringView layer) noexcept;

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
    bool Refuse(Text&& message) noexcept;
    bool Fail(StringView what, ErrorCode error, Text&& message) noexcept;
    // 에셋 세션이 열려 있는지다.
    bool HasAssets() const noexcept;
    // 도구 설정의 머티리얼이다. 고르지 않았으면 null이다.
    Result<AssetId> ReadMaterial() const noexcept;
    // rows에 도구 설정의 값을 채운다.
    Result<void> ReadValues(Array<TerrainNewLayer>& rows) const noexcept;
    // 줄의 값을 change로 바꾼다.
    template <class Change>
    bool ChangeRow(StringView title, StringView layer, const Change& change) noexcept;

    const TerrainToolTarget& target_;
    TerrainToolDocument& document_;
    const TerrainToolPreferences& preferences_;
    TerrainEditorWorldService& service_;
    editor::EditorAssetSession* assets_;
    const TerrainPaintLayerEditing& folder_;
    TerrainMaterialLayers materialLayers_;
    Delegate<void()> ended_;
    Optional<TerrainEditNotice> notice_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
