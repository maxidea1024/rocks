#pragma once

#include "AssetBrowserFileDialogPurpose.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <DesktopDialogs/FileDialogFilter.h>
#include <Localization/Text.h>
#include <Meta/TypeSchema.h>
#include <UiCore/SystemModalService.h>

namespace rocks {
class AssetImporterTable;
class TypeRegistry;
} // namespace rocks

namespace rocks::ui {
class Element;
} // namespace rocks::ui

namespace rocks::editor {

// Asset Browser의 파일 열기 대화상자다(Docs/Design/RocksStrata 23.5절 세부 3·4 — UE
// ContentBrowserUtils ImportAssetsWithDialog). 보기가 요청(까닭·대상)을 두고 이 객체의 Run을
// 시스템 모달 task, Deliver를 그 이어짐(둘 다 약한 고리 — 보기가 먼저 사라지면 돌지 않는다)으로
// 맡긴다. Run은 임포터 표로 형식 필터를 만들고 OS 대화상자를 연 뒤 결과를 두고, Deliver가 범위를
// 닫은 뒤 결과를 보기 콜백으로 넘긴다(임포트 진행 창이 범위 밖에서 열리게 — 23.9절 1). 마지막으로
// 고른 폴더를 기억해 다음 대화상자의 시작 폴더로 쓴다(패널이 사는 동안 — 저장은 후속).
//
// 수명: 보기가 SharedPtr로 쥐고 콜백은 보기를 날 포인터로 잡는다(보기가 이 객체보다 오래 산다).
// UI 스레드 전용이다.
//
// 사용 예(보기):
//   (void)dialog_->Prepare(AssetBrowserFileDialogPurpose::Import, "/Game/Props");
//   (void)service->Post(ui::SystemModalTask::CreateWeak(dialog_, &AssetBrowserImportDialog::Run),
//                       ui::SystemModalDone::CreateWeak(dialog_,
//                       &AssetBrowserImportDialog::Deliver));
class AssetBrowserImportDialog {
public:
    // 대화상자 결과다: chosen이 참이면 files(OS 경로)를 고름, 거짓이면 취소, 오류면 대화상자 오류.
    // target은 Prepare가 받은 대상(폴더 또는 에셋 논리 경로)이고 콜백 동안만 산다.
    using PickedCallback = Delegate<void(AssetBrowserFileDialogPurpose, StringView target,
                                         const Result<bool>& chosen, Span<const String> files)>;

    // importers는 세션 표(nullptr이면 필터 없이 모든 파일), types는 출력 타입 이름(nullptr이면
    // 임포터 이름 — Warning)이다. 둘 다 이 객체보다 오래 산다. textOwner는 제목·필터 이름을 그
    // 요소가 붙은 창의 언어로 푸는 요소다(이 객체를 쥔 보기 — 이 객체보다 오래 산다, OS 파일
    // 대화상자를 열 때 푼다).
    AssetBrowserImportDialog(Allocator& allocator, const AssetImporterTable* importers,
                             TypeRegistry* types, const ui::Element& textOwner) noexcept;

    void SetOnPicked(PickedCallback&& onPicked) noexcept;

    // 다음 Run의 까닭과 대상을 둔다. 오류: 이미 맡긴 요청이 있으면 Busy(먼저 것이 돌 때까지), 빈
    // 대상 InvalidArgument, 할당 실패 OutOfMemory.
    Result<void> Prepare(AssetBrowserFileDialogPurpose purpose, StringView target) noexcept;
    // 맡긴 요청을 버린다(Post 실패 — 다음 Prepare가 Busy가 되지 않게).
    void Cancel() noexcept;
    bool IsPending() const noexcept {
        return pending_;
    }

    // 시스템 모달 task다: 필터·제목을 만들고 owner를 부모로 대화상자를 열어 결과를 둔다. 요청이
    // 없으면 아무것도 하지 않는다(Warning).
    void Run(const ui::SystemModalOwner& owner) noexcept;
    // 시스템 모달 이어짐이다(범위를 닫은 뒤 — STD59 (6)): Run이 둔 결과를 콜백으로 넘긴다(콜백이
    // 임포트를 시작해 진행 창이 열린다). Run이 결과를 두지 않았으면 아무것도 하지 않는다.
    void Deliver() noexcept;

    // 임포터 표로 형식 필터를 만든다: "All Import Files"(모든 임포터 확장자 한 목록) 다음 출력
    // 타입마다 하나(등록 순서, 같은 출력 타입 임포터의 확장자를 합침, 확장자 없는 임포터는 뺀다).
    // 임포터가 없으면 필터도 없다. 오류: 할당 실패.
    Result<void> BuildFilters() noexcept;
    Span<const desktop_dialogs::FileDialogFilter> Filters() const noexcept {
        return filters_.View();
    }

    // 다음 대화상자의 시작 폴더다(비면 OS 기본).
    StringView LastDirectory() const noexcept {
        return lastDirectory_.View();
    }

private:
    // 출력 타입 하나의 필터 재료다.
    struct TypeGroup {
        explicit TypeGroup(Allocator& allocator) noexcept : name(allocator), extensions(allocator) {
        }

        TypeId type{};
        String name;
        Array<StringView> extensions;
    };

    Result<void> ResolveInto(const Text& text, String& out) const noexcept;
    Result<void> NameGroup(TypeGroup& group, StringView importerName) const noexcept;
    void RememberDirectory(StringView file) noexcept;

    Allocator& allocator_;
    const AssetImporterTable* importers_;
    TypeRegistry* types_;
    const ui::Element& textOwner_;
    PickedCallback onPicked_;
    AssetBrowserFileDialogPurpose purpose_ = AssetBrowserFileDialogPurpose::Import;
    String target_;
    bool pending_ = false;
    // Run이 둔 결과다(Deliver가 넘기고 비운다).
    bool picked_ = false;
    Result<bool> chosen_ = Result<bool>::Success(false);
    Array<String> files_;
    String lastDirectory_;
    // 필터 재료와 필터(BuildFilters가 다시 채운다 — 필터는 재료를 가리킨다).
    String allName_;
    Array<StringView> allExtensions_;
    Array<TypeGroup> groups_;
    Array<desktop_dialogs::FileDialogFilter> filters_;
};

} // namespace rocks::editor
