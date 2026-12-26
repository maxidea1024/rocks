#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../Layers/TerrainLayerAction.h"
#include "../../Layers/TerrainLayerPreviews.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Shell/ShellPathDialogArgs.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

class TerrainEditMode;
class TerrainWorldDisplay;
struct TerrainAutoFillOptions;
struct TerrainLayerEntry;

namespace ui {

class Element;

} // namespace ui

// Target Layers 묶음의 화면이 부르는 명령이다(Docs/Design/Terrain 8.10.5절). 지형을 바꾸는 일은
// TerrainPaintLayerEditing이 하고, 여기서는 묻는 창과 고르는 창, 이름 고치기의 예약, 화면의
// 수식키와 보기 모드를 다룬다. 줄과 메뉴가 함께 쥔다.
//
// 사용 예:
//   auto commands = SharedPtr<TerrainLayerCommands>::TryMake(allocator);
//   commands.Value()->Attach(mode);
//   commands.Value()->AddLayer();           // 더하고 이름 고치기를 예약한다
//   ...
//   commands.Value()->Detach();             // 모드가 끝나기 전
//
// 수명: 줄이 이 객체를 쥐므로 모드보다 오래 남을 수 있다. Detach 뒤에는 아무 일도 하지 않는다. UI
// 스레드 전용이다.
class TerrainLayerCommands final : public EnableSharedFromThis<TerrainLayerCommands> {
public:
    TerrainLayerCommands() noexcept = default;

    TerrainLayerCommands(const TerrainLayerCommands&) = delete;
    TerrainLayerCommands& operator=(const TerrainLayerCommands&) = delete;

    // mode는 Detach까지 켜져 있다.
    void Attach(TerrainEditMode& mode) noexcept {
        mode_ = &mode;
    }
    void Detach() noexcept {
        mode_ = nullptr;
        renaming_ = {};
        previews_.Clear();
        previewErrors_.Clear();
    }
    // 없으면 null이다.
    TerrainEditMode* Mode() const noexcept {
        return mode_;
    }

    // 줄이 쓰는 글자와 에셋 재료다. 배치가 줄을 짓기 전에 준다.
    void SetRowUi(const editor::InspectorRowUi& ui) noexcept {
        ui_ = ui;
    }
    const editor::InspectorRowUi& RowUi() const noexcept {
        return ui_;
    }

    // 목록의 layer다. 없으면 null이다. 목록이 다시 읽힐 때까지 유효하다.
    const TerrainLayerEntry* Find(Name layer) const noexcept;

    // entry의 썸네일이 그릴 머티리얼이다(8.10.5절 TND41). 없으면 null이다: 머티리얼이 쓰지 않는
    // layer, 프로젝트 설정으로 껐을 때, 화면의 에셋 관리자가 아직 없을 때. 쥔 것은 Detach 뒤에
    // IsValid가 거짓이 된다. 오류: TerrainLayerPreviews::Acquire의 오류.
    Result<SharedPtr<DerivedAssetUse>> AcquirePreview(const TerrainLayerEntry& entry) noexcept;
    // 지금 썸네일을 그리는지다(TerrainEditMode::ShowsLayerPreviews). 셸이 썸네일 서비스를 주지
    // 않으면 거짓이다.
    bool ShowsPreviews() const noexcept;
    // layer의 썸네일을 준비한 결과를 적는다. 그 layer의 새 오류면 참이다: 줄을 다시 짓거나 같은
    // layer가 두 곳에 보여도 같은 까닭은 한 번만 알린다.
    bool NotePreviewResult(Name layer, ErrorCode error) noexcept;

    // --- 고르기와 지금 상태

    bool IsSelected(Name layer) const noexcept;
    void Select(Name layer) noexcept;
    // 지금 누르면 layer에 하는 일이다. 수식키는 from이 있는 창에서 읽는다(초점이 어디에 있어도
    // 된다).
    TerrainLayerAction Action(Name layer, const ui::Element& from) const noexcept;
    // Layer Usage와 Layer Debug 보기인지다.
    bool ShowsUsage() const noexcept;
    bool ShowsDebug() const noexcept;
    // Layer Debug에서 layer를 보일 색이다(TerrainWorldDisplay의 bit). 보이지 않으면 0이다.
    uint8 DebugChannel(Name layer) const noexcept;
    // layer를 channel로 보인다(TerrainEditMode::SetLayerDebugChannel).
    void SetDebugChannel(Name layer, uint8 channel) noexcept;

    // --- 목록

    // layer를 더하고 그 이름 고치기를 예약한다.
    void AddLayer() noexcept;
    // from이 붙은 창 위에 묻고 layer info를 채운다.
    void AskAutoFill(const ui::Element& from) noexcept;
    void AskRemove(Name layer, const ui::Element& from) noexcept;
    // Reorder가 layer를 target의 아래에 놓는지다. 거짓이면 위다.
    bool GoesBelow(Name layer, Name target) const noexcept;
    // 보이는 차례에서 layer를 target의 자리로 옮긴다.
    void Reorder(Name layer, Name target) noexcept;
    void SetSubtractive(Name layer, bool isSubtractive) noexcept;

    // --- 이름

    void RequestRename(Name layer) noexcept {
        renaming_ = layer;
    }
    // 이름 고치기를 기다리는 layer다. 줄이 화면에 붙은 다음 프레임에 시작한다. 없으면 빈 이름이다.
    Name PendingRename() const noexcept {
        return renaming_;
    }
    void ForgetRename() noexcept {
        renaming_ = {};
    }
    // layer의 이름을 text로 쓸 수 없으면 거짓이고 problem이 까닭이다.
    bool CheckName(Name layer, StringView text, Text& problem) const noexcept;
    // 지금 이름과 같으면 아무 일도 없다.
    void Rename(Name layer, StringView text) noexcept;

    // --- layer info

    // asset을 layer에 넣을 수 있는지다. 읽지 못하면 거짓이다.
    bool CanAssign(Name layer, const AssetId& asset) const noexcept;
    // null이면 떼어 낸다.
    void Assign(Name layer, const AssetId& asset) noexcept;
    // 만들 경로를 고르게 하고, 만든 에셋을 에셋 브라우저에 보인다.
    void AskCreateInfo(Name layer, const ui::Element& from) noexcept;
    // layerName의 새 layer info를 만들 경로를 묻는다. 고르면 accept를 부른다. 취소하거나 창을 열지
    // 못하면(Error 로그) 부르지 않는다.
    void AskInfoPath(StringView layerName, const ui::Element& from,
                     editor::PathDialogCallback&& accept) noexcept;
    // 만든 layer info를 에셋 브라우저에 보인다. null이면 아무 일도 없다.
    void ShowInfo(const AssetId& layerInfo) noexcept;
    // layer info의 편집기를 연다.
    void OpenInfo(const AssetId& layerInfo) noexcept;

    // --- 메뉴

    // Import/Export 도구로 옮긴다.
    void OpenTransfer() noexcept;

private:
    // 마지막으로 적은 썸네일의 결과다.
    struct PreviewError {
        Name layer{};
        ErrorCode error = ErrorCode::None;
    };

    TerrainWorldDisplay* Display() const noexcept;
    void AutoFill(const TerrainAutoFillOptions& options) noexcept;

    TerrainEditMode* mode_ = nullptr;
    editor::InspectorRowUi ui_;
    TerrainLayerPreviews previews_;
    Array<PreviewError> previewErrors_{TerrainAllocator()};
    Name renaming_{};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
