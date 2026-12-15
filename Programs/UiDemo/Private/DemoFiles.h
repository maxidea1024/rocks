#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks::ui {

class VectorImageAtlas;

} // namespace rocks::ui

// 데모가 저장소에서 읽는 파일이다(시험 글꼴·ICU 데이터·갤러리 문자열). 경로는 엔진 폴더(Engine/)를
// 기준으로 하고, 엔진 폴더는 HostConfig FindEngineDirectory로 찾는다.
//
// 사용 예:
//   Array<uint8> bytes(allocator);
//   auto read = ReadEngineFile("Source/ThirdParty/IcuData/.../icudt79l.dat", bytes);
namespace rocks::ui {

// 엔진 폴더 기준 relative 파일 전체를 out에 읽는다(HostConfig ReadEngineFile — 기본 상한). 오류는
// 그 함수와 같다. 실패하면 out의 내용은 정하지 않는다.
Result<void> ReadEngineFile(StringView relative, Array<uint8>& out) noexcept;

// 엔진 공용 아이콘(Engine/Content/Ui/Icons), 데모 전용 SVG(저장소 루트 기준
// Programs/UiDemo/Content/Icons — 키는 "UiDemo/…")와 생성 이미지를 atlas에 등록하고 그 수를
// 돌려준다. 엔진 폴더를 찾지 못하면 NotFound, 경로가 너무 길면 Overflow, 등록 실패는 그 오류다.
// 실패는 경로·원인과 함께 경고 로그다.
Result<usize> RegisterDemoIcons(VectorImageAtlas& atlas) noexcept;

// 저장소 루트(엔진 폴더의 부모) 기준 relative 경로를 out에 만든다(예: "Programs/UiDemo/Content/
// PixelReference" — 기준 이미지 폴더). 엔진 폴더나 그 부모를 찾지 못하면 NotFound, 경로가 버퍼를
// 넘으면 Overflow, 할당 실패는 OutOfMemory다.
Result<void> RepositoryPath(StringView relative, String& out) noexcept;

} // namespace rocks::ui
