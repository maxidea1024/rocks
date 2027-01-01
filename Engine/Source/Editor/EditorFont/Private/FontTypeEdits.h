#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <EditorBackend/AssetEditing/AssetImporterSwitch.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

class EditCommands;
class EditDocument;

// 종류를 바꾸는 실행 취소 기록의 제목이다.
inline constexpr StringView FontTypeEditTitle = "Change Font Type";

// Prebaked 글꼴을 On Demand로 바꾸고 구운 자료를 비운다(Docs/Design/Font 17.6절). 조합 글꼴은 빈
// 채다. 페이지 에셋과 임포트 기록은 남는다: 실행 취소가 페이지를 다시 가리키고, 다시 구울 때 그
// 설정으로 시작한다. 실행 취소 하나다. 이미 On Demand면 아무것도 하지 않는다. 오류: 읽기 전용
// PermissionDenied, 편집 명령의 거부와 실패.
Result<void> MakeFontOnDemand(EditDocument& document, EditCommands& commands,
                              ObjectHandle font) noexcept;

// On Demand 글꼴을 구우며 Prebaked로 바꾸는 임포트의 앞뒤 편집이다(17.6절). 임포트 앞에서 종류를
// 바꾸고 조합 글꼴을 비우며, 뒤에서 목록에서 빠진 보조 typeface를 지운다. 임포트까지 실행 취소
// 하나이고 어느 하나라도 실패하면 모두 되돌아간다.
//
// 사용 예:
//   PrebakedSwitchEdits edits(allocator, packages, font);
//   (void)reimport->Import({.source = file, .options = options,
//                           .change = {.importer = PrebakedFontImporterName,
//                                      .title = FontTypeEditTitle, .edits = &edits}});
class PrebakedSwitchEdits final : public AssetReimportEdits {
public:
    PrebakedSwitchEdits(Allocator& allocator, EditorPackageSet& packages,
                        ObjectHandle font) noexcept;

    Result<void> BeforeImport(TransactionHistory& history) noexcept override;
    Result<void> AfterImport(TransactionHistory& history) noexcept override;

private:
    EditorPackageSet& packages_;
    ObjectHandle font_{};
    // 목록에서 뺀 보조 typeface다(빈 자리와 겹친 것은 빼고).
    Array<ObjectHandle> removed_;
};

} // namespace rocks::editor
