#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

class EditCommands;
class EditDocument;
class ShellExtensions;
struct AssetEditorSampleArgs;
struct CompositeFontEditArgs;

// 셸 self-test가 여는 글꼴 에셋 둘과, 창 검사가 그것에 하는 편집이다(Docs/Design/Font 17.14절 10).
// 엔진 글꼴의 사본을 쓰므로 글꼴 파일을 가져오지 않고도 글자가 있는 창을 본다.
inline constexpr StringView FontFaceSampleSource = "/Engine/Fonts/Faces/Roboto_Regular";

// 엔진 에셋 source의 사본을 args.path에 만들고 그 id를 준다. 오류: 열린 에셋 세션이 없음 NotReady,
// EditorAssetSession::CreateAssetFrom의 오류(까닭은 로그에 남는다).
//
// 사용 예:
//   auto font = MakeFontEditorSample(allocator, extensions, EngineFontPath, args);
Result<AssetId> MakeFontEditorSample(Allocator& allocator, const ShellExtensions& extensions,
                                     StringView source, const AssetEditorSampleArgs& args) noexcept;

// 기본 typeface에 첫 entry와 같은 face를 쓰는 entry를 더한다(미리보기에 한 줄이 는다). 오류: 기본
// typeface가 비었음 NotFound, CompositeFontEdits의 오류.
Result<void> AddSelfCheckEntry(Allocator& allocator, const CompositeFontEditArgs& args) noexcept;

// face의 거리장을 켠다(미리보기가 줄을 고르게 하거나, 프로젝트가 꺼 두었다고 알린다). 오류: 필드를
// 찾지 못함, 편집 명령의 거부와 실패.
Result<void> EnableSelfCheckDistanceField(Allocator& allocator, const EditDocument& document,
                                          EditCommands& commands, ObjectHandle face) noexcept;

} // namespace rocks::editor
