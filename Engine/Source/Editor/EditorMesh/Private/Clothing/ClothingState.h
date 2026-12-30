#pragma once

#include "ClothEditing.h"
#include "ClothSnapshot.h"

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <EditorBackend/Documents/DocumentListener.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

class AssetEditorWindow;
class EditCommands;
class EditDocument;

// 스킨 메시 창의 천 상태다(Docs/Design/MeshEditor 12.2절 MXD28, 12.5절 6): 메시의 천 사본, 고른
// 천·LOD·마스크, 편집 명령. Clothing 탭의 목록과 Details가 함께 읽는다. 고르기는 실행 취소 대상이
// 아니고, 탭을 닫아도 창이 살아 있는 동안 남는다. 소유 스레드 전용이다.
//
// 문서가 바뀌면 천을 다시 읽고 고른 천을 이름으로 찾는다. 찾지 못했을 때 천 수가 그대로면(이름
// 바꾸기와 그 실행 취소) 같은 번호를 쓰고, 아니면 고르기를 비운다. LOD와 마스크 번호는 남은 수로
// 줄인다.
//
// 사용 예:
//   auto state = SharedPtr<ClothingState>::TryMake(allocator, allocator);
//   state->Start({.document = document, .commands = commands, .mesh = mesh, .window = window});
//   state->SetOnChanged(Delegate<void()>::CreateRaw(this, &ClothingPanel::Sync));
//   state->SelectCloth(0);
class ClothingState final : private DocumentListener {
public:
    // 고른 것이 없음을 뜻하는 번호다.
    static constexpr uint32 None = NumericLimits<uint32>::Max();

    // document·commands·window는 Release까지 산다. window는 없어도 된다(알림을 띄우지 않는다).
    struct StartArgs {
        EditDocument* document = nullptr;
        EditCommands* commands = nullptr;
        ObjectHandle mesh{};
        AssetEditorWindow* window = nullptr;
    };

    explicit ClothingState(Allocator& allocator) noexcept;
    ~ClothingState() noexcept;

    ClothingState(const ClothingState&) = delete;
    ClothingState& operator=(const ClothingState&) = delete;

    // 천을 읽고 문서를 듣기 시작한다. 고른 것은 없다. 오류: 재료가 모자람 InvalidArgument, 두 번
    // AlreadyExists, 메시 읽기의 오류.
    Result<void> Start(const StartArgs& args) noexcept;
    // 문서를 놓는다. 그 뒤에는 천이 없고 고칠 수 없다. 알리지 않는다.
    void Release() noexcept;

    // 천·고르기가 바뀔 때마다 부른다(하나만 — 탭 내용). 부르는 동안 다시 걸 수 없다.
    void SetOnChanged(Delegate<void()>&& changed) noexcept {
        changed_ = Move(changed);
    }

    const ClothSnapshot& Snapshot() const noexcept {
        return snapshot_;
    }

    uint32 ClothIndex() const noexcept {
        return cloth_;
    }

    uint32 LodIndex() const noexcept {
        return lod_;
    }

    uint32 MaskIndex() const noexcept {
        return mask_;
    }

    // 고른 것의 값이다(없으면 null). 다음 문서 바뀜까지 유효하다.
    const ClothSnapshot::Cloth* SelectedCloth() const noexcept;
    const ClothSnapshot::Lod* SelectedLod() const noexcept;
    const ClothSnapshot::Mask* SelectedMask() const noexcept;

    // 천을 고르면 LOD 0과 마스크 0을, LOD를 고르면 마스크 0을 고른다(UE SClothAssetSelector).
    // 범위를 벗어난 번호는 비우기다.
    void SelectCloth(uint32 cloth) noexcept;
    void SelectLod(uint32 lod) noexcept;
    void SelectMask(uint32 mask) noexcept;

    ClothEditing& Editing() noexcept {
        return editing_;
    }

    bool CanEdit() const noexcept {
        return editing_.CanEdit();
    }

    // 천을 다시 읽을 때마다 커진다. 열린 메뉴의 번호가 아직 맞는지 본다.
    uint64 Generation() const noexcept {
        return generation_;
    }

    // name의 글을 out에 쓴다(빈 이름은 "None"). 오류: Release 뒤 NotReady, pool·할당의 오류.
    Result<void> NameText(Name name, String& out) const noexcept;

private:
    void OnRevisionChanged(const EditDocument& document, uint64 revision) noexcept override;
    // 고른 마스크와 LOD를 남은 수로 줄인다.
    void ClampSelection() noexcept;

    Allocator& allocator_;
    EditDocument* document_ = nullptr;
    ClothEditing editing_;
    ClothSnapshot snapshot_;
    uint32 cloth_ = None;
    uint32 lod_ = None;
    uint32 mask_ = None;
    uint64 generation_ = 0;
    Delegate<void()> changed_;
};

} // namespace rocks::editor
