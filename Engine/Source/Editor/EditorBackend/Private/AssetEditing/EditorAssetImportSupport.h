#pragma once

#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Containers/Array.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>

// 세션 임포트·재임포트가 함께 쓰는 도움 함수다(Docs/Design/RocksStrata/23-AssetImport.ko.md 23.3절
// 4, Docs/Design/MeshEditor 10.11절).
namespace rocks::editor {

// text를 논리 경로로 푼다. 규칙 위반은 report 진단 InvalidPath다.
Result<LogicalPath> ParseImportPath(const ProjectLayout& layout, StringView text,
                                    AssetOperationReport& report) noexcept;

// 결과의 주 출력·추가 출력·독립 에셋을 이 순서로 report에 옮긴다(경로는 imported, id는 ids, 독립
// 에셋 수는 companionCount). ids는 null이어도 된다. 오류: 할당 실패.
Result<void> TakeImportResult(AssetImportResult& result, AssetOperationReport& report,
                              Array<AssetId>* ids) noexcept;

} // namespace rocks::editor
