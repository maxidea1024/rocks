#pragma once

#include "MeshEditTarget.h"

#include <AssetDatabase/AssetImportFile.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <MeshTools/Clothing/ClothingEditing.h>
#include <MeshTools/Import/InterchangeMesh.h>

namespace rocks {

class MeshFileReaderRegistry;
class MeshSource;
class NamePool;
struct CarriedMorphs;
struct MeshLodImportInput;

} // namespace rocks

namespace rocks::ui {
class Element;
} // namespace rocks::ui

namespace rocks::editor {

class AssetEditorWindow;
class EditorAssetSession;
class ImportFileDialog;

// 메시 파일 하나를 연 메시에 읽어 들이는 임포트들(LOD·스킨 메시의 형상과 가중치)이 함께 쓰는
// 도움이다(Docs/Design/MeshEditor 10.14절 5·11.4절 2): 파일 물음, 읽기와 검사, 옛 원본 읽기, 로그와
// 알림. 메시는 바꾸지 않는다. subject는 로그에 쓰는 영어 이름이다("LOD 1", "The geometry"). 소유
// 스레드 전용이다.

// 읽은 파일과 그 메시다.
struct MeshFile {
    explicit MeshFile(Allocator& allocator) noexcept : file(allocator), mesh(allocator) {
    }

    AssetImportFile file;
    mesh_import::InterchangeMesh mesh;
};

// 파일에서 무엇을 쓰는지다.
enum class MeshFileUse : uint8 {
    // 스킨 없는 메시다.
    Static,
    // 스킨 메시다. 본이 있어야 한다.
    Skinned,
    // 형상만 쓴다. 파일의 스킨은 있어도 되고 없어도 된다.
    Geometry,
};

// path(절대 OS 경로)를 out에 읽는다. 사용 예:
//   MeshFile file(allocator);
//   Text reason;
//   if (!ReadMeshFile(assets, readers, MeshFileUse::Geometry, "The geometry", path, file, reason))
//   {
//       ShowFailure(reason);
//   }
// 오류: 읽을 수 없는 형식 Unsupported, 파일과 리더의 오류, 삼각형이 없음 InvalidArgument, 할당
// 실패. 실패하면 reason에 창에 보일 까닭을 주고 로그를 남긴다. out은 버린다.
Result<void> ReadMeshFile(EditorAssetSession& assets, const MeshFileReaderRegistry& readers,
                          MeshFileUse use, StringView subject, StringView path, MeshFile& out,
                          Text& reason) noexcept;

// 실패를 Error 로그에 남기고 창에 보일 까닭을 준다.
Text MeshImportFailure(StringView subject, StringView path, ErrorCode error,
                       AssetDiagnosticCode code = {}) noexcept;

// 파일을 쓴 뒤 알릴 것(소스 폴더 밖의 절대 경로, 빠진 속성)을 로그에 남기고 경고 수를 준다.
// recorded는 파일의 자리를 메시에 적었는지다(적지 않았으면 경로는 알리지 않는다).
usize ReportMeshFile(StringView subject, StringView path, const MeshFile& file,
                     bool recorded) noexcept;

// file의 자리와 다시 계산할 법선·접선을 input에 적는다. record가 거짓이면 자리는 비워 둔다. 오류:
// 할당 실패.
Result<void> DescribeMeshInput(const MeshFile& file, bool record,
                               MeshLodImportInput& input) noexcept;

// 옛 원본이 있는데 읽지 못할 때다.
enum class PreviousSourceUse : uint8 {
    // Warning을 남기고 없는 것으로 본다. 섹션 설정과 프로필을 옮기지 못할 뿐이다.
    Optional,
    // 옛 값을 지켜야 하는 임포트다. Error를 남기고 그 오류로 실패한다.
    Required,
};

// LOD lod의 옛 원본을 source에, 섹션(다각형 묶음)의 슬롯 이름을 groups에 읽는다. 원본이 없거나
// 읽지 못하면(Optional) hasSource가 거짓이다. 오류: 메시 읽기의 오류, 원본 읽기의 오류(Required),
// 할당 실패.
Result<void> ReadMeshLod(const MeshEditTarget& target, uint32 lod, PreviousSourceUse use,
                         MeshSource& source, bool& hasSource, Array<String>& groups) noexcept;

// names가 쥔 글을 가리키는 목록을 만든다. 오류: 할당 실패.
Result<void> ViewNames(Span<const String> names, Array<StringView>& out) noexcept;

// bulk 참조만 복사한다(쓰기가 원본 값을 옮긴 뒤 실패해도 뗄 수 있게). 오류: 할당 실패.
Result<void> CopyMeshSourceRefs(const MeshSourceData& from, MeshSourceData& to) noexcept;

// element가 붙은 창에서 읽을 수 있는 메시 파일 하나를 묻는다. recorded(기록된 파일)의 폴더를 처음
// 보인다. 오류: 창에 붙은 요소가 없음 NotReady, ImportFileDialog::Open의 오류, 할당 실패.
Result<void> AskMeshFile(Allocator& allocator, const SharedPtr<ImportFileDialog>& dialog,
                         const SharedPtr<ui::Element>& element,
                         const MeshFileReaderRegistry& readers, Text&& title,
                         StringView recorded) noexcept;

// 성공을 알린다(window가 null이면 아무것도 하지 않는다). warnings가 0이 아니면 그 수와 로그 링크를
// 단다.
void NotifyMeshImport(Allocator& allocator, AssetEditorWindow* window, Text&& text,
                      usize warnings) noexcept;

// 창에 보일 이름이다(이름이 없으면 "None").
Text MeshNameText(NamePool& names, Name name) noexcept;

// 로그에 쓸 이름이다(이름이 없으면 "None", 얻지 못하면 "?"). 글은 buffer가 쥔다.
StringView MeshNameForLog(NamePool& names, Name name, String& buffer) noexcept;

// LOD lod에서 떨어진 천 cloths(메시의 천 번호)를 Warning으로 남긴다.
void WarnUnboundCloths(Allocator& allocator, const MeshEditTarget& target, NamePool& names,
                       Span<const LostClothBinding> cloths) noexcept;

// 천 하나의 이름을 이미 알 때의 같은 Warning이다(쓴 뒤 창이 닫혀 메시를 볼 수 없어도 남긴다).
void WarnUnboundCloth(Allocator& allocator, NamePool& names, Name cloth, uint32 lod) noexcept;

// LOD lod에 파일로 넣은 morph target을 그 LOD의 새 원본 source로 옮긴다(17.10절 MX9f3). 옛 morph는
// 넣을 때 쓴 원본(FindMorphTargetBase)에서 읽는다. 그 원본을 읽지 못하면 모두 out.dropped가 된다.
// 정적 메시면 아무 일도 하지 않는다. 오류: CarryMorphTargets의 오류.
Result<void> CarryImportedMorphs(const MeshEditTarget& target, NamePool& names, uint32 lod,
                                 MeshSource& source, CarriedMorphs& out) noexcept;

// 옮기지 못한 morph target을 Warning으로 남긴다.
void WarnDroppedMorphs(Allocator& allocator, NamePool& names, uint32 lod,
                       Span<const Name> morphs) noexcept;

// 편집 중인 메시를 먼저 적용하지 못해 임포트하지 못한 까닭이다(Docs/Design/MeshModeling 3.4절).
Text ImportMeshEditsReasonText() noexcept;

} // namespace rocks::editor
