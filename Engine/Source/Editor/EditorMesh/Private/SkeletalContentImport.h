#pragma once

#include "MeshEditTarget.h"

#include <EditorFramework/Import/ImportFileDialog.h>
#include <EditorFramework/Shell/AssetWindowReimport.h>

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <MeshTools/Clothing/ClothingEditing.h>
#include <Localization/Text.h>
#include <Mesh/SkeletalMesh/SkeletalMeshContent.h>

namespace rocks {

class MeshFileReaderRegistry;
struct SkeletalSkinDiagnostic;
struct SkeletalSkinPlan;
struct StagedSkeletalSkin;

} // namespace rocks

namespace rocks::ui {
class Element;
} // namespace rocks::ui

namespace rocks::editor {

class AssetEditorWindow;
class EditorAssetSession;
class MeshEditorExtensions;
struct MeshFile;

// 스킨 메시 편집기 창 하나의 Reimport Content다(Docs/Design/MeshEditor 11.4절 — UE "Reimport
// Geometry Only"·"Reimport Skinning And Weights Only"). 형상만, 또는 본과 스킨 가중치만 다른 파일의
// 것으로 바꾼다. 차례는 파일 정하기(기록된 파일이나 물음) → 진행 창 → 파일 읽기와 검사 → 원본 bulk
// 두기 → 실행 취소 기록 하나로 쓰기 → 알림이나 실패 창이다. 쓰기가 도중에 실패하면 되돌린다.
// 저장하지 않는다. 메시 전체를 다시 읽는 것은 AssetWindowReimport다.
//
// 수명: SharedPtr로 만든다(파일 물음의 늦은 결과를 약하게 잡는다). Start의 포인터 재료는
// Release까지 빌린다. 창이 쥐고, 내용을 놓을 때 Release를 부른다. UI 스레드 전용이다.
//
// 사용 예:
//   auto import = SharedPtr<SkeletalContentImport>::TryMake(allocator, allocator);
//   import.Value()->Start({.document = document, .commands = commands, .mesh = mesh,
//                          .assets = assets, .readers = readers, .window = window,
//                          .reimport = reimport});
//   import.Value()->SetElement(docks);
//   (void)import.Value()->Import(SkeletalMeshContent::Geometry, AssetReimportMode::NewFile);
class SkeletalContentImport final : public EnableSharedFromThis<SkeletalContentImport> {
public:
    // 임포트가 끝났음을 알린다: 메시를 고쳤으면 참, 실패했거나 파일을 고르지 않았으면 거짓이다.
    using DoneCallback = Delegate<void(bool imported)>;

    struct StartArgs {
        EditDocument* document = nullptr;
        EditCommands* commands = nullptr;
        ObjectHandle mesh{};
        // 파일을 읽을 세션이다. null이면 임포트할 수 없다.
        EditorAssetSession* assets = nullptr;
        // 읽을 수 있는 메시 파일 형식이다. null이거나 비었으면 임포트할 수 없다.
        const MeshFileReaderRegistry* readers = nullptr;
        // 실패 창과 알림을 띄울 창이다. null이면 로그만 남는다.
        AssetEditorWindow* window = nullptr;
        // 기본 원본의 파일을 아는 재임포트다. null이면 기본 원본이 없는 것으로 본다.
        const AssetWindowReimport* reimport = nullptr;
        // 메시를 고치기 전에 알릴 확장들이다(Docs/Design/MeshModeling 3.4절 — 없어도 된다).
        MeshEditorExtensions* extensions = nullptr;
    };

    // 메시가 적은 내용 원본의 상태다.
    struct Sources {
        // 형상이나 가중치를 따로 읽은 파일이 하나라도 있다.
        bool separate = false;
        // 마지막으로 읽은 내용이다.
        SkeletalMeshContent last = SkeletalMeshContent::All;
    };

    explicit SkeletalContentImport(Allocator& allocator) noexcept;
    ~SkeletalContentImport() noexcept;

    SkeletalContentImport(const SkeletalContentImport&) = delete;
    SkeletalContentImport& operator=(const SkeletalContentImport&) = delete;

    // 오류: 문서·편집 명령·메시가 없음 InvalidArgument.
    Result<void> Start(const StartArgs& args) noexcept;
    // 파일 물음을 띄울 요소다(창에 붙은 것 — 언어와 시스템 모달).
    void SetElement(const SharedPtr<ui::Element>& element) noexcept;
    // 파일 열기 대화상자를 바꾼다(시험 — 비우면 OS 대화상자).
    void SetPresenter(ImportFileDialog::Presenter&& presenter) noexcept;
    // 더는 시작하지 않고 열린 물음의 결과를 버린다.
    void Release() noexcept;

    // 도는 중이거나 파일을 묻는 중이다.
    bool IsBusy() const noexcept;
    // 지금 시작할 수 있는지다: 고칠 수 있는 메시이고, 임포트할 수 있는 세션과 읽을 형식이 있고, 앞
    // 임포트가 끝났다. 매 프레임 물어도 된다.
    bool CanImport() const noexcept;

    // 메시의 내용 원본 상태다. 오류: Release 뒤 NotReady, 메시 읽기의 오류.
    Result<Sources> ReadSources() const noexcept;
    // content를 다시 읽을 파일을 out에 쓴다. 따로 읽은 파일의 기록이 없으면(All은 늘) 기본 원본의
    // 파일이다. 지금 루트로 풀지 못하면 기록된 상대 경로, 파일을 모르면 빈 글이다. 오류: Release 뒤
    // NotReady, 메시 읽기의 오류, 할당 실패.
    Result<void> SourceFile(SkeletalMeshContent content, String& out) const noexcept;

    // content(Geometry나 SkinWeights)를 다시 읽는다. Recorded면 SourceFile의 파일이고, 그 파일이
    // 없거나 NewFile이면 묻는다. 고른 파일은 그 내용의 기록이 된다. 묻지 않으면 돌아오기 전에
    // 끝난다. 시작한 뒤의 실패는 창으로 알리고 여기서는 성공이다.
    //
    // done은 끝난 뒤 한 번 부른다. 그 안에서 다른 임포트를 시작해도 된다. 오류를 돌려주었거나
    // 끝나기 전에 Release를 불렀으면 부르지 않는다. 오류: Release 뒤 NotReady, 앞 임포트가 안 끝남
    // Busy, 그 밖에 CanImport가 거짓이거나 content가 All InvalidArgument, 메시 읽기의 오류, 할당
    // 실패.
    Result<void> Import(SkeletalMeshContent content, AssetReimportMode mode,
                        DoneCallback&& done = {}) noexcept;
    // 묻지 않고 path(절대 OS 경로)를 읽어 content의 기록으로 적는다(self-test). 돌아오기 전에
    // 끝난다. 오류와 시작한 뒤의 실패는 Import와 같다.
    Result<void> ImportFile(SkeletalMeshContent content, StringView path) noexcept;

private:
    // 다시 읽을 파일이다.
    struct FoundFile {
        explicit FoundFile(Allocator& allocator) noexcept : path(allocator) {
        }

        String path;
        bool exists = false;
        // 그 내용의 기록에서 왔는지다(거짓이면 기본 원본의 파일).
        bool own = false;
    };

    // CanImport에서 도는 중인지를 뺀 것이다(파일 물음의 결과를 받을 때).
    bool CanWrite() const noexcept;
    Result<void> CheckStart(SkeletalMeshContent content) const noexcept;
    Result<void> FindFile(SkeletalMeshContent content, FoundFile& out) const noexcept;
    Result<void> EnsureDialog() noexcept;
    // 파일을 묻는다. 여는 데 실패하면 실패 창이고 거짓이다.
    bool AskFile(SkeletalMeshContent content, StringView recorded) noexcept;
    void OnPicked(const Result<bool>& chosen, Span<const String> files) noexcept;
    // 고른 파일을 읽는다. 메시를 고쳤으면 참이다.
    bool UsePicked(const Result<bool>& chosen, Span<const String> files) noexcept;
    // path를 읽어 메시에 쓴다. record면 path를 content의 기록으로 적는다. 고쳤으면 참이다.
    bool Run(SkeletalMeshContent content, StringView path, bool record) noexcept;
    // 파일을 읽고 검사해 메시에 쓴다. 성공하면 경고 수, 실패하면 reason이 까닭이다.
    Result<usize> ImportGeometry(StringView path, bool record, Text& reason) noexcept;
    Result<usize> ImportSkin(StringView path, bool record, Text& reason) noexcept;
    // 원본 bulk를 두고 실행 취소 기록 하나로 쓴다. 실패하면 메시와 bulk를 되돌린다.
    Result<void> WriteGeometry(const MeshFile& file, bool record,
                               Span<const StringView> previousGroups, Span<const Name> keptMorphs,
                               Array<LostClothBinding>& lost) noexcept;
    Result<void> WriteSkin(const MeshFile& file, bool record, ObjectHandle skeleton,
                           SkeletalSkinPlan& plan) noexcept;
    // 원본이 있는 모든 LOD를 plan에 읽는다.
    Result<void> LoadLods(SkeletalSkinPlan& plan) const noexcept;
    // 본과 가중치의 까닭을 Error 로그로 남긴다(창이 없어도 까닭이 남는다).
    void LogSkinProblem(StringView path, const SkeletalSkinDiagnostic& problem) const noexcept;
    Text SkinReason(const SkeletalSkinDiagnostic& problem) const noexcept;
    // 청한 쪽에 끝났음을 알린다. 콜백이 창을 닫을 수 있으므로 부른 뒤에는 이 객체를 쓰지 않는다.
    void Finish(bool imported) noexcept;
    void ShowFailure(SkeletalMeshContent content, const Text& reason) noexcept;

    Allocator& allocator_;
    MeshEditTarget target_;
    MeshEditorExtensions* extensions_ = nullptr;
    EditDocument* document_ = nullptr;
    EditorAssetSession* assets_ = nullptr;
    const MeshFileReaderRegistry* readers_ = nullptr;
    AssetEditorWindow* window_ = nullptr;
    const AssetWindowReimport* reimport_ = nullptr;
    ImportFileDialog::Presenter presenter_;
    WeakPtr<ui::Element> element_;
    SharedPtr<ImportFileDialog> dialog_;
    // 열린 물음의 내용과 도는 임포트의 끝 알림이다.
    SkeletalMeshContent asked_ = SkeletalMeshContent::Geometry;
    DoneCallback done_;
    bool running_ = false;
    bool progressWarned_ = false;
};

} // namespace rocks::editor
