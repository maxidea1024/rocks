#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::ui {

class Element;

} // namespace rocks::ui

namespace rocks::editor {

class AssetEditorWindow;
class AssetWindowReimport;
class EditDocument;
class EditedFontFiles;
class ExportFileDialog;

// 내보낼 FontFace와 그 창의 서비스다. 포인터는 모두 Release까지 산다. reimport와 window는 null일 수
// 있다(시험). dialog가 비면 첫 Request가 만든다(시험이 정해 둔 답을 주는 대화상자를 넘긴다).
struct FontFaceExportArgs {
    const EditDocument* document = nullptr;
    ObjectHandle face{};
    AssetId asset{};
    const EditorPackageSet* packages = nullptr;
    EditedFontFiles* files = nullptr;
    const AssetWindowReimport* reimport = nullptr;
    AssetEditorWindow* window = nullptr;
    SharedPtr<ExportFileDialog> dialog{};
};

// 열린 FontFace의 글꼴 파일을 그대로 내보낸다(Docs/Design/Font 17.11절 — UE
// FFontFaceDetailsCustomization::OnExportAsClicked). 저장하지 않은 재임포트도 지금 내용으로 나간다.
// 에셋은 바뀌지 않으므로 읽기 전용이어도 된다.
//
// 사용 예:
//   auto exporter = SharedPtr<FontFaceExport>::TryMake(allocator, allocator, args);
//   if (exporter.Value()->CanExport()) { exporter.Value()->Request(*anchor); }
//   ...
//   exporter.Value()->Release();             // 문서를 닫기 전
//
// 수명: SharedPtr로 쥔다. 대화상자가 열린 동안 놓으면 결과를 버린다. UI 스레드 전용이다.
class FontFaceExport final : public EnableSharedFromThis<FontFaceExport> {
public:
    FontFaceExport(Allocator& allocator, const FontFaceExportArgs& args) noexcept;

    FontFaceExport(const FontFaceExport&) = delete;
    FontFaceExport& operator=(const FontFaceExport&) = delete;

    // 글꼴 파일이 있고 앞 대화상자가 닫혔는지다. 매 프레임 물어도 된다.
    bool CanExport() const noexcept;
    // from이 붙은 창에서 저장할 파일을 묻고, 고르면 쓴다. 결과와 열지 못한 까닭은 창의 알림이다.
    void Request(const ui::Element& from) noexcept;

    // 처음 채울 파일 이름이다("Title.ttf"). 확장자는 원본 파일의 것이고, 모르면 내용으로 정한다.
    // 오류: 글꼴 파일이 없음 NotFound, 할당 실패.
    Result<String> SuggestedFileName() const noexcept;
    // 글꼴 파일의 byte를 그대로 path에 쓴다(대화상자 다음의 길 — 시험이 바로 부른다). 오류: 잘못된
    // 경로 InvalidArgument, 글꼴 파일이 없음 NotFound, 읽기와 쓰기의 오류.
    Result<void> WriteTo(StringView path) const noexcept;

    // 문서와 창을 놓는다.
    void Release() noexcept;

private:
    void Finish(const Result<bool>& chosen, StringView file) noexcept;
    void NotifyDone(StringView file) const noexcept;
    void NotifyFailed(ErrorCode error) const noexcept;

    Allocator& allocator_;
    FontFaceExportArgs args_;
    // 마지막에 고른 폴더를 기억한다. 받지 않았으면 첫 Request가 만든다.
    SharedPtr<ExportFileDialog> dialog_{};
};

} // namespace rocks::editor
