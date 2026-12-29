#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <DesktopDialogs/FileDialogFilter.h>
#include <Localization/Text.h>
#include <Meta/TypeSchema.h>
#include <UiCore/SystemModalService.h>

namespace rocks {
class AssetImporterTable;
class TypeRegistry;
} // namespace rocks

namespace rocks::desktop_dialogs {
struct OpenFileDialogArgs;
} // namespace rocks::desktop_dialogs

namespace rocks::ui {
class Element;
} // namespace rocks::ui

namespace rocks::editor {

// 임포트할 파일을 묻는 요청 하나다. title은 여는 요소가 붙은 창의 언어로 푼다. directory는 처음
// 보일 폴더(OS 경로)이고, 비었거나 없는 폴더면 마지막에 고른 폴더다. outputType이 있으면 그 타입을
// 만드는 임포터의 확장자만 보인다(없으면 모든 임포터). extensions(점 없는 소문자)가 있으면 임포터
// 표 대신 그 확장자만 filterName 하나로 보인다 — 에셋을 만들지 않고 파일을 읽는 기능용이다. 그
// 글자들은 대화상자가 열릴 때까지 산다(배열은 복사한다).
struct ImportFileDialogRequest {
    Text title{};
    StringView directory{};
    TypeId outputType{};
    Span<const StringView> extensions{};
    Text filterName{};
    bool multiple = false;
};

// 임포트·재임포트가 함께 쓰는 파일 열기 대화상자다(Docs/Design/RocksStrata 23.5절 세부 3·4,
// Docs/Design/MeshEditor 10.13절 6 — UE ContentBrowserUtils ImportAssetsWithDialog·
// FReimportManager::GetNewReimportPath). Open이 창 호스트의 시스템 모달 task를 맡긴다. 이번
// 프레임을 낸 뒤 임포터 표로 형식 필터를 만들어 OS 대화상자를 열고, 범위를 닫은 뒤 결과를 콜백으로
// 넘긴다 (그래서 콜백에서 임포트 진행 창을 열 수 있다). 마지막으로 고른 폴더를 기억한다.
//
// 수명: SharedPtr로 쥔다. task는 약한 고리라 쥔 쪽이 먼저 놓으면 결과가 오지 않는다.
// importers·types는 이 객체보다, Open의 from은 대화상자가 열릴 때까지(또는 이 객체를 놓을 때까지)
// 오래 산다. UI 스레드 전용이다.
//
// 사용 예:
//   auto dialog = SharedPtr<ImportFileDialog>::TryMake(allocator, allocator, session.Importers(),
//                                                      &types);
//   dialog.Value()->SetOnPicked(ImportFileDialog::PickedCallback::CreateWeakLambda(token,
//       [this](const Result<bool>& chosen, Span<const String> files) noexcept {
//           if (chosen && chosen.Value()) { Import(files); }
//       }));
//   if (auto opened = ImportFileDialog::Open(dialog.Value(), *this,
//                                            {.title = ImportTitle, .multiple = true}); !opened) {
//       /* 알린다 */
//   }
class ROCKS_EDITORFRAMEWORK_API ImportFileDialog {
public:
    // 대화상자 결과다: chosen이 참이면 files(OS 경로)를 고름, 거짓이면 취소, 오류면 대화상자 오류.
    using PickedCallback = Delegate<void(const Result<bool>& chosen, Span<const String> files)>;
    // OS 대화상자를 여는 함수다(desktop_dialogs::ShowOpenFileDialog와 같은 계약 — 시험이 바꾼다).
    using Presenter = Delegate<Result<bool>(Allocator&, const desktop_dialogs::OpenFileDialogArgs&,
                                            Array<String>& files)>;

    // importers는 세션 표(null이면 필터 없이 모든 파일), types는 출력 타입 이름(null이면 임포터
    // 이름 — Warning)이다.
    ImportFileDialog(Allocator& allocator, const AssetImporterTable* importers,
                     TypeRegistry* types) noexcept;

    void SetOnPicked(PickedCallback&& onPicked) noexcept;
    // 비우면 OS 대화상자다.
    void SetPresenter(Presenter&& presenter) noexcept;

    // from이 붙은 창 위에 다음 프레임에 연다. 오류: self가 비었거나 title이 무효 InvalidArgument,
    // 앞 요청이 아직 열리지 않음 Busy, from이 시스템 모달을 주는 창에 붙지 않음 Unsupported, 할당
    // 실패·맡기기의 오류. 실패하면 요청은 남지 않는다.
    static Result<void> Open(const SharedPtr<ImportFileDialog>& self, const ui::Element& from,
                             ImportFileDialogRequest&& request) noexcept;

    // 맡긴 요청이 있는지다(결과를 넘기면 거짓).
    bool IsPending() const noexcept {
        return pending_;
    }

    // 임포터 표로 형식 필터를 만든다: "All Import Files"(모든 임포터 확장자 한 목록) 다음 출력
    // 타입마다 하나(등록 순서, 같은 출력 타입 임포터의 확장자를 합침, 확장자 없는 임포터는 뺀다).
    // outputType이 있으면 그 타입의 필터 하나뿐이고, 임포터가 기본은 아니지만 읽을 수 있는
    // 확장자(AssetImporterInfo::readableExtensions)도 넣는다. 맞는 임포터가 없으면 필터도 없다.
    // textOwner는 필터 이름을 그 창의 언어로 푸는 요소다. 오류: 할당 실패.
    Result<void> BuildFilters(const ui::Element& textOwner, TypeId outputType = {}) noexcept;
    Span<const desktop_dialogs::FileDialogFilter> Filters() const noexcept {
        return filters_.View();
    }

    // 마지막으로 고른 폴더다(비면 OS 기본).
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

    // 시스템 모달 task와 그 이어짐이다.
    void Run(const ui::SystemModalOwner& owner) noexcept;
    void Deliver() noexcept;
    Result<bool> Show(const ui::SystemModalOwner& owner) noexcept;
    Result<void> NameGroup(TypeGroup& group, StringView importerName) const noexcept;
    // 요청이 준 확장자로 필터 하나를 만든다.
    Result<void> BuildRequestFilter(const ui::Element& textOwner) noexcept;
    void RememberDirectory(StringView file) noexcept;

    Allocator& allocator_;
    const AssetImporterTable* importers_;
    TypeRegistry* types_;
    PickedCallback onPicked_;
    Presenter presenter_;
    // 맡긴 요청이다(textOwner_는 Run까지만 쓴다).
    const ui::Element* textOwner_ = nullptr;
    Text title_;
    String directory_;
    TypeId outputType_{};
    Array<StringView> requestExtensions_;
    Text requestFilterName_;
    bool multiple_ = false;
    bool pending_ = false;
    // Run이 둔 결과다(Deliver가 넘기고 비운다).
    bool ran_ = false;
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
