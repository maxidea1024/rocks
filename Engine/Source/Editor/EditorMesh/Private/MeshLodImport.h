#pragma once

#include "MeshEditTarget.h"

#include <EditorFramework/Import/ImportFileDialog.h>

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>

namespace rocks {

class MeshFileReaderRegistry;
struct AssetImportFile;
struct MeshFileReader;
struct SkeletalLodDiagnostic;

} // namespace rocks

namespace rocks::mesh_import {
struct InterchangeMesh;
} // namespace rocks::mesh_import

namespace rocks::ui {
class Element;
} // namespace rocks::ui

namespace rocks::editor {

class AssetEditorWindow;
class EditorAssetSession;

// LOD 원본 파일을 어디서 얻는지다.
enum class MeshLodImportMode : uint8 {
    // 그 LOD의 기록된 파일이다. 기록이나 파일이 없으면 묻는다.
    Recorded,
    // 늘 새 파일을 묻는다.
    NewFile,
};

// 메시 편집기 창 하나의 LOD 임포트다(Docs/Design/MeshEditor 10.14절 5 — UE FbxMeshUtils::
// ImportMeshLODDialog·FLODUtilities::ImportCustomLOD). 차례는 파일 정하기(기록된 파일이나 물음) →
// 진행 창 → 파일 읽기와 검사 → 원본 bulk 두기 → 편집 명령 하나 → 알림이나 실패 창이다. 읽기와
// 검사가 끝나기 전에는 메시를 바꾸지 않고, 쓰기가 도중에 실패하면 되돌린다. 저장하지 않는다.
//
// 수명: SharedPtr로 만든다(파일 물음의 늦은 결과를 약하게 잡는다). Start의 포인터 재료는
// Release까지 빌린다. 창이 쥐고, 내용을 놓을 때 Release를 부른다. UI 스레드 전용이다.
//
// 사용 예:
//   auto import = SharedPtr<MeshLodImport>::TryMake(allocator, allocator);
//   import.Value()->Start({.kind = kind, .document = document, .commands = commands,
//                          .mesh = mesh, .assets = assets, .readers = readers,
//                          .window = window});
//   import.Value()->SetElement(docks);
//   (void)import.Value()->Import(1, MeshLodImportMode::Recorded);
class MeshLodImport final : public EnableSharedFromThis<MeshLodImport> {
public:
    struct StartArgs {
        MeshEditorKind kind = MeshEditorKind::Static;
        EditDocument* document = nullptr;
        EditCommands* commands = nullptr;
        ObjectHandle mesh{};
        // 파일을 읽을 세션이다. null이면 LOD를 임포트할 수 없다.
        EditorAssetSession* assets = nullptr;
        // 읽을 수 있는 메시 파일 형식이다. null이거나 비었으면 LOD를 임포트할 수 없다.
        const MeshFileReaderRegistry* readers = nullptr;
        // 실패 창과 알림을 띄울 창이다. null이면 로그만 남는다.
        AssetEditorWindow* window = nullptr;
    };

    explicit MeshLodImport(Allocator& allocator) noexcept;
    ~MeshLodImport() noexcept;

    MeshLodImport(const MeshLodImport&) = delete;
    MeshLodImport& operator=(const MeshLodImport&) = delete;

    // 오류: 문서·편집 명령·메시가 없음 InvalidArgument.
    Result<void> Start(const StartArgs& args) noexcept;
    // 파일 물음을 띄울 요소다(창에 붙은 것 — 언어와 시스템 모달).
    void SetElement(const SharedPtr<ui::Element>& element) noexcept;
    // 파일 열기 대화상자를 바꾼다(시험 — 비우면 OS 대화상자).
    void SetPresenter(ImportFileDialog::Presenter&& presenter) noexcept;
    // 더는 시작하지 않고 열린 물음의 결과를 버린다.
    void Release() noexcept;

    // 지금 시작할 수 있는지다: 고칠 수 있는 메시이고, 임포트할 수 있는 세션과 읽을 형식이 있고, 앞
    // 임포트가 끝났다. 매 프레임 물어도 된다.
    bool CanImport() const noexcept;
    // 만들 수 있는 LOD 수의 상한이다.
    uint32 MaxLods() const noexcept;
    // LOD lod를 임포트한다. lod가 LOD 수와 같으면 끝에 새로 만든다. 묻지 않으면 돌아오기 전에
    // 끝나고, 물으면 고른 뒤에 한다. 시작한 뒤의 실패는 창으로 알리고 여기서는 성공이다. 오류:
    // Release 뒤 NotReady, 앞 임포트가 안 끝남 Busy, 그 밖에 CanImport가 거짓이거나 lod가 0이거나
    // 만들 수 없는 번호 InvalidArgument, 할당 실패.
    Result<void> Import(uint32 lod, MeshLodImportMode mode) noexcept;

    // 묻지 않고 path(절대 OS 경로)를 LOD lod로 임포트한다(self-test). 돌아오기 전에 끝난다. 오류와
    // 시작한 뒤의 실패는 Import와 같다.
    Result<void> ImportFile(uint32 lod, StringView path) noexcept;

    // 따로 넣은 LOD를 LOD 1부터 차례로 다시 임포트한다(10.14절 7 — UE "Reimport Mesh + LODs"의 뒤
    // 절반, StaticMeshEditor.cpp 1909행). 기본 메시와 함께 온 LOD와 생성 LOD는 건너뛴다. 기록된
    // 파일이 없는 LOD는 하나씩 묻고, 취소한 LOD만 건너뛴다. 실행 취소 기록은 LOD마다 하나, 성공
    // 알림과 실패 창은 끝에 하나씩이다. 대상이 없으면 아무 일도 없다. 오류: Release 뒤 NotReady,
    // 앞 임포트가 안 끝남 Busy, 그 밖에 CanImport가 거짓 InvalidArgument, 메시 읽기의 오류, 할당
    // 실패. NotReady가 아니면 창으로도 알린다(기본 메시만 바뀐 채 끝났음을 사용자가 알게).
    Result<void> ImportCustomLods() noexcept;

    // LOD lod의 기록만 path(절대 OS 경로)로 바꾼다. 다시 읽지 않는다. 비면 기록을 지운다. 실행
    // 취소 하나다. 거짓이면 그대로이고 까닭은 Warning이다.
    bool SetSourceFile(uint32 lod, StringView path) noexcept;
    // 기록할 파일을 물어 SetSourceFile을 부른다. 오류는 Import와 같다.
    Result<void> BrowseSourceFile(uint32 lod) noexcept;
    // LOD lod에 기록된 파일의 절대 경로를 out에 쓴다. 지금 루트로 풀지 못하면 기록된 상대 경로다.
    // 기록이 없으면 빈 글이다. 그 파일이 있는지는 보지 않는다. 오류: 없는 LOD
    // InvalidArgument, 메시 읽기의 오류, 할당 실패.
    Result<void> SourceFile(uint32 lod, String& out) const noexcept;

private:
    // 파일 물음의 쓰임이다.
    enum class Question : uint8 {
        Import,
        Record,
    };

    // 임포트 한 번의 결과 글이다. reason이 비면 성공이다.
    struct Outcome {
        Text reason{};
        usize warnings = 0;
    };

    // 여러 LOD를 잇달아 임포트하는 동안의 상태다. 결과는 끝에 한꺼번에 알린다.
    struct Batch {
        bool active = false;
        // 다음에 볼 LOD와, 시작할 때의 LOD 수다.
        uint32 next = 1;
        uint32 count = 0;
        uint32 imported = 0;
        // 마지막으로 임포트한 LOD다(하나뿐일 때의 알림 글).
        uint32 lastImported = 0;
        usize warnings = 0;
        // 실패한 LOD마다 한 줄이다(없으면 빈 글).
        Text failures{};
    };

    bool IsBusy() const noexcept;
    // CanImport에서 도는 중인지를 뺀 것이다(파일 물음의 결과를 받을 때).
    bool CanWrite() const noexcept;
    // LOD lod가 따로 넣은 원본 LOD인지다.
    Result<bool> IsCustomLod(uint32 lod) const noexcept;
    // ImportCustomLods의 앞검사와 batch_ 채우기다(오류는 같다).
    Result<void> StartBatch() noexcept;
    // 다음 대상부터 이어 간다. 파일을 물으면 돌아오고, 답이 오면 다시 부른다.
    void ContinueBatch() noexcept;
    // LOD 수가 바뀌었거나 쓸 수 없게 되었으면 까닭을 한 번 적고 남은 LOD를 그만둔다(남은 번호가
    // 다른 LOD를 가리킬 수 있다).
    void CheckBatch() noexcept;
    void StopBatch() noexcept;
    void FinishBatch() noexcept;
    // 시작할 수 있는지 보고 못 하는 까닭을 준다(Import·BrowseSourceFile의 오류).
    Result<void> CheckStart(uint32 lod, uint32 lodLimit) const noexcept;
    Result<uint32> LodCount() const noexcept;
    // 임포트할 수 있는 번호면 지금 LOD 수다. 오류는 Import와 같다.
    Result<uint32> CheckTarget(uint32 lod) const noexcept;
    // 기록된 파일을 푼다. 풀지 못한 까닭은 Info로 남긴다. exists를 주면 파일이 있는지도 본다(풀지
    // 못했으면 거짓).
    Result<void> FindRecorded(uint32 lod, String& out, bool* exists) const noexcept;
    // path를 LOD lod의 기록으로 쓴다(빈 글은 지우기). 까닭은 Warning으로도 남긴다.
    Result<void> WriteSourceFile(uint32 lod, StringView path) noexcept;
    Result<void> EnsureDialog() noexcept;
    // 파일을 묻는다. recorded는 처음 보일 폴더를 정한다. 여는 데 실패하면 실패 창이다.
    void AskFile(Question question, uint32 lod, uint32 lodCount, StringView recorded) noexcept;
    void OnPicked(const Result<bool>& chosen, Span<const String> files) noexcept;
    // 고른 파일 하나를 물음의 쓰임대로 쓴다.
    void UsePicked(const Result<bool>& chosen, Span<const String> files) noexcept;
    void Run(uint32 lod, StringView path) noexcept;
    // 파일을 읽고 검사해 메시에 쓴다.
    Outcome Perform(uint32 lod, StringView path) noexcept;
    // 지금 LOD의 묶음 이름(names가 글을 쥔다)과 옛 원본을 읽는다. 옛 원본이 없거나 읽지 못하면
    // hasPrevious가 거짓이다. 오류: 메시 읽기의 오류, 할당 실패.
    Result<void> ReadPrevious(uint32 lod, MeshSource& previous, bool& hasPrevious,
                              Array<String>& names) const noexcept;
    // 원본 bulk를 두고 편집 명령 하나로 쓴다. 실패하면 메시와 bulk를 되돌린다.
    Result<void> Write(uint32 lod, const mesh_import::InterchangeMesh& read,
                       Span<const StringView> groups, Span<const StringView> previousGroups,
                       const AssetImportFile& file, Array<uint32>& unbound) noexcept;
    Text BoneReason(const SkeletalLodDiagnostic& problem) const noexcept;
    Text NameText(Name name) const noexcept;
    // 빠진 프로필과 천을 Warning으로 남긴다.
    void WarnDropped(uint32 lod, Span<const Name> profiles, Span<const uint32> cloths) noexcept;
    // 성공을 알린다(묶음이면 수만 모은다).
    void NotifySuccess(uint32 lod, usize warnings) noexcept;
    void PostSuccess(Text&& text, usize warnings) noexcept;
    // 오류 창을 띄운다(묶음이면 글만 모은다 — 로그는 부르는 쪽이 남긴다).
    void ShowFailure(uint32 lod, const Text& reason) noexcept;
    // 파일 물음의 실패다. 글이 물음의 쓰임(임포트·기록)을 따른다.
    void ShowQuestionFailure(uint32 lod, const Text& reason) noexcept;

    Allocator& allocator_;
    MeshEditorKind kind_ = MeshEditorKind::Static;
    MeshEditTarget target_;
    EditDocument* document_ = nullptr;
    EditorAssetSession* assets_ = nullptr;
    const MeshFileReaderRegistry* readers_ = nullptr;
    AssetEditorWindow* window_ = nullptr;
    ImportFileDialog::Presenter presenter_;
    WeakPtr<ui::Element> element_;
    SharedPtr<ImportFileDialog> dialog_;
    // 열린 물음의 쓰임과, 물을 때의 LOD 번호와 LOD 수다.
    Question question_ = Question::Import;
    uint32 askedLod_ = 0;
    uint32 askedCount_ = 0;
    Batch batch_{};
    bool running_ = false;
    bool progressWarned_ = false;
};

} // namespace rocks::editor
