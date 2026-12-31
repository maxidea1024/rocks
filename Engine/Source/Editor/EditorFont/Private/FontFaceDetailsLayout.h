#pragma once

#include <AssetRuntime/BulkData.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <EditorFramework/Shell/AssetDetailsLayout.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

class EditDocument;
class EditedFontFiles;
class FontFaceEditorWindow;
struct EditedFontFile;

// FontFace 세부의 맨 위 행이다(Docs/Design/Font 17.11절 — UE FFontFaceDetailsCustomization).
// "Font Face" 범주의 처음에 원본 파일 줄(이름, 파일 고르기, 내보내기)과 파일에 든 face의 목록을
// 보인다. 비트맵뿐인 글꼴이면 거리장 스위치에 켤 수 없다고 알린다.
//
// 문서가 바뀔 때마다 다시 지으면 끌던 슬라이더가 끊긴다. 글꼴 파일이나 임포트 기록이 달라졌을 때만
// 다시 짓는다(OnDocumentChanged).
//
// 사용 예:
//   layout.Attach({…});
//   const InspectorInstanceLayout layouts[] = {layout.MakeLayout()};
//   args.instanceLayouts = layouts;          // 세부를 만드는 동안만 읽는다
//
// 수명: 세부 보기가 놓일 때까지 산다(보기가 이 객체를 부른다). UI 스레드 전용이다.
class FontFaceDetailsLayout final {
public:
    // 행의 재료다. 포인터는 모두 Detach까지 산다.
    struct Args {
        FontFaceEditorWindow* window = nullptr;
        const EditDocument* document = nullptr;
        ObjectHandle face{};
        AssetId asset{};
        const EditorPackageSet* packages = nullptr;
        EditedFontFiles* files = nullptr;
    };

    explicit FontFaceDetailsLayout(Allocator& allocator) noexcept;

    FontFaceDetailsLayout(const FontFaceDetailsLayout&) = delete;
    FontFaceDetailsLayout& operator=(const FontFaceDetailsLayout&) = delete;

    void Attach(const Args& args) noexcept {
        args_ = args;
    }

    void Detach() noexcept;

    // 세부 보기에 걸 배치다(이 객체를 가리킨다).
    InspectorInstanceLayout MakeLayout() noexcept;

    // 문서가 바뀌었다. 글꼴 파일이나 임포트 기록이 달라졌으면 행을 다시 짓게 한다.
    void OnDocumentChanged() const noexcept;
    // 행을 다시 짓게 한다(재임포트가 끝난 뒤).
    void Refresh() const noexcept {
        refresh_.Request();
    }

    // 마지막으로 지은 행의 글이다(시험). 파일 이름이나 "None"·"Unknown"이고, 도움말은 전체 경로다.
    const Text& SourceText() const noexcept {
        return sourceText_;
    }

    const Text& SourceToolTip() const noexcept {
        return sourceToolTip_;
    }

    // 마지막으로 지은 face 행의 수다(시험).
    usize FaceRowCount() const noexcept {
        return faceRows_;
    }

private:
    Result<void> Customize(InspectorLayoutBuilder& layout) noexcept;
    // 원본 파일의 글을 정한다.
    void ReadSourceTexts() noexcept;
    Result<void> AddSourceRow(InspectorLayoutBuilder& layout) noexcept;
    Result<void> AddFaceRows(InspectorLayoutBuilder& layout, const EditedFontFile& file) noexcept;
    Result<SharedPtr<ui::Element>> MakeSourceValue(Allocator& allocator) noexcept;

    Allocator& allocator_;
    Args args_{};
    // 마지막 짓기의 위젯 재료와 다시 짓기 요청이다(짓기마다 새로 읽는다).
    InspectorRowUi rowUi_{};
    InspectorRefreshRequest refresh_{};
    // 마지막으로 지은 내용이다. 이것과 달라지면 다시 짓는다.
    BulkDataRef source_{};
    Array<uint8> record_;
    Text sourceText_{};
    Text sourceToolTip_{};
    usize faceRows_ = 0;
};

} // namespace rocks::editor
