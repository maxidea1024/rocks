#pragma once

#include "ValueEditorSupport.h"

#include <Core/Memory/SharedPtr.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class Element;

} // namespace rocks::ui

namespace rocks::editor {

// 에셋 칸 메뉴 Browse 선택기 크기다(UE SPropertyMenuAssetPicker 300×300 — 33.13절 5).
inline constexpr Vec2 InspectorAssetBrowserSize{300.0f, 300.0f};

// 에셋 칸(AssetId·Soft·에셋 문서 객체 참조)의 값·메뉴 상태다(Docs/Design/RocksStrata 33.13절 5 —
// UE SPropertyMenuAssetPicker의 Current Asset·Browse 동작). 콤보(InspectorAssetCombo)·Use Selected·
// 찾아가기 단추가 SharedPtr로 함께 쥔다. 메뉴 밖에서도 부를 수 있다(시험).
//
// 사용 예(메뉴 항목):
//   menu.AddEntry(EditText, {.execute = ..., .canExecute = ... state->CanEdit() ...});
//
// 수명: handle의 원본·platform 함수는 이 객체보다 오래 산다(값 칸 공장 규칙). UI 스레드 전용이다.
class InspectorAssetMenu {
public:
    // 행 값 읽기 결과다(same은 모든 대상이 같은 값, pickable은 선택기 고름으로 보일 수 있는 값 —
    // Soft 하위 객체 경로·하위 객체 참조면 거짓, asset은 그 값의 에셋).
    struct Current {
        bool same = false;
        bool pickable = false;
        AssetId asset{};
    };

    InspectorAssetMenu(Allocator& allocator, const FieldHandle& handle,
                       const ui::Platform& platform, bool readOnly) noexcept;

    const FieldHandle& Handle() const noexcept {
        return handle_;
    }

    bool IsReadOnly() const noexcept {
        return readOnly_;
    }

    // "None"·Clear가 있는지다(필드 NoClear면 거짓).
    bool IsClearable() const noexcept {
        return clearable_;
    }

    Current Read() const noexcept;
    // 콤보 글이다: 에셋 이름, 빈 값 "None", 대상마다 다르면 "Multiple Values", 색인에 없으면
    // "Missing Asset".
    Text Label() const noexcept;

    // Current Asset 묶음(UE 순서 Edit·Copy·Paste·Clear)이다. Can*이 거짓이면 항목을 끈다(Edit는
    // 값이 없으면 항목도 없다 — UE와 같다).
    bool HasValue() const noexcept;
    bool CanEdit() const noexcept;
    void Edit() const noexcept;
    bool CanCopy() const noexcept;
    void Copy() const noexcept;
    // 클립보드 글이 이 칸에 맞는 에셋으로 풀릴 때 참이다(UE CanPaste).
    bool CanPaste() const noexcept;
    void Paste() noexcept;
    bool CanClear() const noexcept;
    void Clear() noexcept;

    // asset을 쓴다(null은 비우기 — 객체 참조는 그 에셋을 열어 대표 객체를 쓴다). 실패는 Warning이고
    // 쓰지 않는다.
    void Pick(AssetId asset) noexcept;
    void UseSelected() noexcept;
    void Browse() const noexcept;
    // 찾아가기는 모든 대상이 같은 비어 있지 않은 값을 가리킬 때만 켠다.
    bool CanBrowse() const noexcept;

    // menu의 Browse 묶음 선택기다(셸 선택기 공장 — List, Single, 처음 고름 = 지금 값, 더 거르기 =
    // AcceptsAsset, 크기 InspectorAssetBrowserSize). 고르거나 Enter면 값을 쓰고 onPicked(메뉴
    // 닫기)를 부른다(선택기는 menu를 약하게 쥔다 — 칸이 먼저 사라지면 쓰지 않는다). 오류: 브라우저
    // 연결·공장 없음 NotReady, 공장 오류, 할당 실패.
    static Result<SharedPtr<ui::Element>> MakeBrowser(const SharedPtr<InspectorAssetMenu>& menu,
                                                      Delegate<void()>&& onPicked) noexcept;

private:
    Allocator& allocator_;
    FieldHandle handle_;
    ValueKind kind_ = ValueKind::Opaque;
    ui::Platform platform_{};
    bool readOnly_ = false;
    bool clearable_ = true;
};

} // namespace rocks::editor
