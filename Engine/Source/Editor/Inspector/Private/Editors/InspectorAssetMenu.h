#pragma once

#include "ValueEditorSupport.h"

#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Inspector/InspectorAssetContext.h>
#include <Inspector/InspectorAssetReferenceCell.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class Element;

} // namespace rocks::ui

namespace rocks::editor {

// 에셋 칸 메뉴 Browse 선택기 크기다(UE SPropertyMenuAssetPicker 300×300 — 33.13절 5).
inline constexpr Vec2 InspectorAssetBrowserSize{300.0f, 300.0f};

// 에셋 칸의 값 연결이다(Docs/Design/RocksStrata 29장 ST6d 세부 7 ST6d5 — 메뉴 동작·글·Warning은
// 하나이고 값을 읽고 쓰는 길만 다르다). 필드 행은 FieldHandle 연결(InspectorAssetMenu::ForField),
// 공개 에셋 칸 InspectorObjectEntryBox는 delegate 연결이다. UI 스레드 전용이다.
class InspectorAssetValue {
public:
    // 값 읽기 결과다(same은 모든 대상이 같은 값, pickable은 선택기 고름으로 보일 수 있는 값 — Soft
    // 하위 객체 경로·하위 객체 참조면 거짓, asset은 그 값의 에셋).
    struct Current {
        bool same = false;
        bool pickable = false;
        AssetId asset{};
        // 값(객체 참조)은 있지만 그 에셋을 모른다(편집 패키지 밖 객체·세션 없음 — 글 "Missing
        // Asset", asset은 비어 있다).
        bool missing = false;
    };

    virtual ~InspectorAssetValue() noexcept = default;

    virtual Current Read() const noexcept = 0;
    // 값이 비었을 때 대신 쓰이는 에셋이다(InspectorAssetEntryArgs::fallback). 없으면 null이다.
    virtual AssetId Fallback() const noexcept {
        return {};
    }

    // 읽기 전용이면 고르기·붙여넣기·비우기가 꺼진다(찾아가기는 둔다).
    virtual bool IsReadOnly() const noexcept = 0;
    // "None"·Clear가 있는지다.
    virtual bool IsClearable() const noexcept = 0;
    // asset을 쓴다(null은 비우기 — 객체 참조는 그 에셋을 열어 대표 객체를 쓴다). 실패는 Warning이고
    // 쓰지 않는다.
    virtual void Write(AssetId asset) noexcept = 0;
    // asset을 이 칸에 둘 수 있는지다(선택기 거르기·붙여넣기).
    virtual Result<bool> Accepts(AssetId asset) const noexcept = 0;
    virtual Result<void> DisplayName(AssetId asset, String& out) const noexcept = 0;
    // 지금 값의 참조 글(Copy)이다.
    virtual Result<void> ReferenceText(String& out) const noexcept = 0;
    virtual Result<AssetId> Parse(StringView text) const noexcept = 0;
    // Asset Browser 선택에서 맞는 첫 에셋이다(Use Selected).
    virtual Result<AssetId> Selected() const noexcept = 0;
    // 지금 값의 에셋을 Asset Browser에서 보인다.
    virtual Result<void> BrowseTo() const noexcept = 0;
    virtual bool CanEditAsset() const noexcept = 0;
    virtual Result<void> EditAsset() const noexcept = 0;
    // 에셋 문맥이다(선택기 공장·썸네일·종류 — 없는 것은 null).
    virtual InspectorAssetContext Context() const noexcept = 0;
    // 연결 동작 오류를 Warning 한 줄로 알린다(action은 "copy the asset of" 같은 동사구).
    virtual void Warn(StringView action, ErrorCode error) const noexcept = 0;
};

// 에셋 칸(AssetId·Soft·에셋 문서 객체 참조, 공개 에셋 칸)의 메뉴 상태다(Docs/Design/RocksStrata
// 33.13절 5 — UE SPropertyMenuAssetPicker의 Current Asset·Browse 동작). 콤보(InspectorAssetCombo)·
// Use Selected·찾아가기 단추가 SharedPtr로 함께 쥔다. 메뉴 밖에서도 부를 수 있다(시험).
//
// 사용 예(필드 행 값 칸):
//   auto menu = InspectorAssetMenu::ForField(allocator, handle, platform, readOnly);
//   if (!menu) { return menu.Error(); }
//
// 수명: 값 연결과 platform 함수의 원본은 이 객체보다 오래 산다(값 칸 공장 규칙). UI 스레드
// 전용이다.
class InspectorAssetMenu {
public:
    using Current = InspectorAssetValue::Current;

    InspectorAssetMenu(Allocator& allocator, SharedPtr<InspectorAssetValue> value,
                       const ui::Platform& platform) noexcept;

    // 필드 행 연결 메뉴다(필드 NoClear면 Clear 없음). 오류: 할당 실패.
    static Result<SharedPtr<InspectorAssetMenu>> ForField(Allocator& allocator,
                                                          const FieldHandle& handle,
                                                          const ui::Platform& platform,
                                                          bool readOnly) noexcept;

    // struct 행 연결 메뉴다(InspectorAssetReferenceCell — 에셋 멤버와 형식 이름 멤버를 함께 쓴다).
    // 오류: 에셋 멤버가 없는 행 NotFound, 에셋 id가 아닌 멤버 TypeMismatch, 할당 실패.
    static Result<SharedPtr<InspectorAssetMenu>>
    ForStruct(Allocator& allocator, const FieldHandle& handle, const ui::Platform& platform,
              bool readOnly, const InspectorAssetReferenceArgs& reference) noexcept;

    bool IsReadOnly() const noexcept {
        return value_->IsReadOnly();
    }

    bool IsClearable() const noexcept {
        return value_->IsClearable();
    }

    Current Read() const noexcept {
        return value_->Read();
    }

    InspectorAssetContext Context() const noexcept {
        return value_->Context();
    }

    // 칸 동작 오류를 Warning 한 줄로 알린다(값 연결 Warn).
    void Warn(StringView action, ErrorCode error) const noexcept {
        value_->Warn(action, error);
    }

    // 콤보 글이다: 에셋 이름, 빈 값 "None"(대신 쓰이는 에셋이 있으면 그 이름), 대상마다 다르면
    // "Multiple Values", 색인에 없으면 "Missing Asset".
    Text Label() const noexcept;
    // 콤보 툴팁이다: 에셋의 논리 경로 전체(UE SPropertyEditorAsset::OnGetToolTip의 패키지 이름).
    // 경로가 없는 상태는 Label과 같다. 칸이 좁아 이름이 보이지 않을 때도 무엇인지 알 수 있다.
    Text ToolTip() const noexcept;
    // 값이 비어 Label이 대신 쓰이는 에셋의 이름인지다. 콤보가 흐리게 보인다.
    bool ShowsFallback() const noexcept;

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

    // asset을 쓴다(값 연결 Write).
    void Pick(AssetId asset) noexcept;
    void UseSelected() noexcept;

    // 끌어 온 asset을 이 칸에 놓을 수 있는지다. 오류: 읽기 전용 PermissionDenied, 맞지 않는 형식과
    // 색인에 없는 에셋 TypeMismatch, 그 밖은 값 연결 Accepts의 오류다.
    Result<void> CheckDrop(AssetId asset) const noexcept;
    void Browse() const noexcept;
    // 찾아가기는 모든 대상이 같은 비어 있지 않은 값을 가리킬 때만 켠다.
    bool CanBrowse() const noexcept;

    // menu의 Browse 묶음 선택기다(셸 선택기 공장 — List, Single, 처음 고름 = 지금 값, 더 거르기 =
    // 값 연결 Accepts, 크기 InspectorAssetBrowserSize). 고르거나 Enter면 값을 쓰고 onPicked(메뉴
    // 닫기)를 부른다(선택기는 menu를 약하게 쥔다 — 칸이 먼저 사라지면 쓰지 않는다). 오류: 브라우저
    // 연결·공장 없음 NotReady, 공장 오류, 할당 실패.
    static Result<SharedPtr<ui::Element>> MakeBrowser(const SharedPtr<InspectorAssetMenu>& menu,
                                                      Delegate<void()>&& onPicked) noexcept;

private:
    Allocator& allocator_;
    SharedPtr<InspectorAssetValue> value_;
    ui::Platform platform_{};
};

} // namespace rocks::editor
