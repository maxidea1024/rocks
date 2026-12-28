#pragma once

#include <AssetDatabase/AssetImporter.h>
#include <Core/Result.h>

namespace rocks {

namespace platform {

class FileSystem;

} // namespace platform

namespace asset_database_detail {

// 주 원본 path와 같은 폴더의, 이름이 같고 끝 번호만 다른 파일을 out에 번호 순으로 둔다(주 원본
// 포함 — Docs/Design/AssetSystem 7.1절 28 A2m 1항). 돌려주는 값은 주 원본의 번호다. 주 원본이
// 있는지는 보지 않는다. 오류: 폴더 읽기 오류, 할당 실패.
//
// 사용 예:
//   Array<AssetImportNumberedFile> files(allocator);
//   auto number = FindNumberedFiles(fileSystem, "D:/Vfx/Smoke_0012.vdb", files);
ROCKS_ASSETDATABASE_API Result<int32>
FindNumberedFiles(platform::FileSystem& files, StringView path,
                  Array<AssetImportNumberedFile>& out) noexcept;

// 파일 이름에서 확장자와 끝 번호를 뗀 줄기다(`Smoke_0012.vdb` → `Smoke_`). 번호가 없으면 확장자만
// 뗀다. name을 가리킨다.
ROCKS_ASSETDATABASE_API StringView NumberedFileStem(StringView name) noexcept;

// 임포터의 Inspect를 부르는 한 자리다(새 임포트·재임포트·FindImporter·ReadImportFile이 같은 입력을
// 주게 — 7.1절 28 A2m 2항). bytes는 하나씩 읽는 임포터면 비운다. 답의 역할이 겹치면
// InvalidArgument다. 성공하면 주 원본의 번호(번호를 찾지 않는 임포터면 NoImportSourceNumber)를
// 주고, 실패하면 진단 코드를 code에 둔다.
Result<int32> InspectImportSource(platform::FileSystem& files, AssetImporter& importer,
                                  StringView path, Span<const uint8> bytes, bool canChooseImporter,
                                  AssetImportInspection& out, AssetDiagnosticCode& code) noexcept;

} // namespace asset_database_detail

} // namespace rocks
