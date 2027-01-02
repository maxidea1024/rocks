#pragma once

#include "../MeshEditTarget.h"

#include <EditorFramework/Import/ImportFileDialog.h>
#include <EditorFramework/Shell/AssetWindowReimport.h>

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>

namespace rocks {

class MeshFileReaderRegistry;
class MeshSource;
struct MorphTargetBase;

} // namespace rocks

namespace rocks::ui {

class Element;

} // namespace rocks::ui

namespace rocks::editor {

class AssetEditorWindow;
class EditorAssetSession;
class MeshEditorExtensions;
class MorphTargetState;
struct MeshFile;

// 스킨 메시 창에서 morph target을 파일로 넣는 흐름이다(Docs/Design/MeshEditor 17.10절 MX9f3 — UE
// SMorphTargetViewer::InternalImportMorphTarget). 차례는 파일 정하기(기록된 파일이나 물음) → 파일
// 읽기와 검사 → 원본 bulk 두기 → 실행 취소 기록 하나로 쓰기이고, 여럿이면 하나씩 되풀이한다. 끝나면
// 성공 알림 하나와, 실패를 모은 창 하나를 띄운다. 쓰기가 도중에 실패하면 되돌린다. 저장하지 않는다.
//
// 수명: SharedPtr로 만든다(파일 물음의 늦은 결과를 약하게 잡는다). Start의 포인터 재료는
// Release까지 빌린다. 소유 스레드 전용이다.
//
// 사용 예:
//   auto import = SharedPtr<MorphTargetImport>::TryMake(allocator, allocator);
//   import.Value()->Start({.document = document, .commands = commands, .mesh = mesh,
//                          .state = state, .assets = assets, .readers = readers,
//                          .window = window});
//   import.Value()->SetElement(docks);
//   (void)import.Value()->Import({}, 0, AssetReimportMode::NewFile);      // 새 morph
//   (void)import.Value()->Import(selected, 1, AssetReimportMode::Recorded); // 고른 morph
class MorphTargetImport final : public EnableSharedFromThis<MorphTargetImport> {
public:
    // 새 morph target을 넣을 때마다 그 이름을 준다. 목록은 이미 새 것이다.
    using ImportedCallback = Delegate<void(Name target)>;

    struct StartArgs {
        EditDocument* document = nullptr;
        EditCommands* commands = nullptr;
        ObjectHandle mesh{};
        SharedPtr<MorphTargetState> state{};
        // 파일을 읽을 세션이다. null이면 임포트할 수 없다.
        EditorAssetSession* assets = nullptr;
        // 읽을 수 있는 메시 파일 형식이다. null이거나 비었으면 임포트할 수 없다.
        const MeshFileReaderRegistry* readers = nullptr;
        // 실패 창과 알림을 띄울 창이다. null이면 로그만 남는다.
        AssetEditorWindow* window = nullptr;
        // 메시를 고치기 전에 알릴 확장들이다(Docs/Design/MeshModeling 3.4절 — 없어도 된다).
        MeshEditorExtensions* extensions = nullptr;
    };

    explicit MorphTargetImport(Allocator& allocator) noexcept;
    ~MorphTargetImport() noexcept;

    MorphTargetImport(const MorphTargetImport&) = delete;
    MorphTargetImport& operator=(const MorphTargetImport&) = delete;

    // 오류: 문서·편집 명령·메시·상태가 없음 InvalidArgument, 두 번 AlreadyExists. 시작하지 않은
    // 것은 CanImport가 거짓이다.
    Result<void> Start(StartArgs&& args) noexcept;
    // 파일 물음을 띄울 요소다(창에 붙은 것).
    void SetElement(const SharedPtr<ui::Element>& element) noexcept;
    // 파일 열기 대화상자를 바꾼다(시험 — 비우면 OS 대화상자).
    void SetPresenter(ImportFileDialog::Presenter&& presenter) noexcept;
    void SetOnImported(ImportedCallback&& imported) noexcept;
    // 더는 시작하지 않고 남은 것과 열린 물음의 결과를 버린다.
    void Release() noexcept;

    // 도는 중이거나 파일을 묻는 중이다.
    bool IsBusy() const noexcept;
    // 지금 시작할 수 있는지다: 고칠 수 있는 메시이고, 임포트할 수 있는 세션과 읽을 형식이 있고, 앞
    // 임포트가 끝났다. 프레임마다 물어도 된다.
    bool CanImport() const noexcept;

    // targets마다 LOD lod에 넣는다. 비었으면 새 morph 하나이고 이름은 고른 파일의 이름이다.
    // Recorded면 기록된 파일을 읽고, 기록이나 그 파일이 없거나 NewFile이면 묻는다. 물음을 취소한
    // 것은 건너뛴다. 묻지 않으면 돌아오기 전에 끝난다. 시작한 뒤의 실패는 창으로 알리고 여기서는
    // 성공이다.
    //
    // 오류: Start 전이거나 Release 뒤 NotReady, 앞 임포트가 안 끝남 Busy, 그 밖에 CanImport가 거짓
    // InvalidArgument, 할당 실패.
    Result<void> Import(Span<const Name> targets, uint32 lod, AssetReimportMode mode) noexcept;

private:
    // 한 번에 청한 것이다.
    struct Batch {
        explicit Batch(Allocator& allocator) noexcept : targets(allocator), failures(allocator) {
        }

        // 비었으면 새 morph 하나다.
        Array<Name> targets;
        uint32 lod = 0;
        AssetReimportMode mode = AssetReimportMode::NewFile;
        bool active = false;
        // 다음에 할 것의 번호다.
        usize next = 0;
        usize imported = 0;
        usize warnings = 0;
        // 실패한 까닭이다. 하나가 한 줄이다.
        Array<Text> failures;

        usize Count() const noexcept {
            return targets.IsEmpty() ? 1 : targets.Size();
        }

        Name TargetAt(usize index) const noexcept {
            return targets.IsEmpty() ? Name{} : targets[index];
        }
    };

    // CanImport에서 도는 중인지를 뺀 것이다(파일 물음의 결과를 받을 때).
    bool CanWrite() const noexcept;
    Result<void> EnsureDialog() noexcept;
    // target에 기록된 파일을 out에 쓴다. 기록이 없거나 지금 루트로 풀지 못하면 exists가 거짓이다.
    Result<void> FindRecorded(Name target, String& out, bool& exists) const noexcept;
    // 남은 것을 이어 한다. 파일을 물으면 돌아오고 답이 다시 부른다.
    void Continue() noexcept;
    void Finish() noexcept;
    // 파일을 묻는다. 여는 데 실패하면 까닭을 모으고 거짓이다.
    bool Ask(Name target, StringView recorded) noexcept;
    void OnPicked(const Result<bool>& chosen, Span<const String> files) noexcept;
    // path를 읽어 target에 쓴다. target이 None이면 새 morph다.
    void Run(Name target, StringView path) noexcept;
    // 파일을 읽고 검사해 메시에 쓴다. 성공하면 경고 수, 실패하면 reason이 까닭이다.
    Result<usize> Perform(StringView name, StringView path, Text& reason) noexcept;
    // 새 morph의 이름을 파일 이름에서 만든다. 같은 이름의 morph가 있으면 그 표기를 쓴다. 이름이 될
    // 수 없으면 reason이 까닭이다.
    Result<void> NameFromFile(StringView path, String& out, Text& reason) const noexcept;
    // 원본 bulk를 두고 실행 취소 기록 하나로 쓴다. 실패하면 메시와 bulk를 되돌린다.
    Result<void> Write(const MeshFile& file, const MeshSource& source, Name target) noexcept;
    // 실패한 까닭을 모은다. 이름을 모르면 name은 빈 글이다.
    void AddFailure(StringView name, const Text& reason) noexcept;
    void AddFailure(Name target, const Text& reason) noexcept;

    Allocator& allocator_;
    MeshEditTarget target_;
    MeshEditorExtensions* extensions_ = nullptr;
    EditDocument* document_ = nullptr;
    SharedPtr<MorphTargetState> state_;
    EditorAssetSession* assets_ = nullptr;
    const MeshFileReaderRegistry* readers_ = nullptr;
    AssetEditorWindow* window_ = nullptr;
    ImportedCallback imported_;
    ImportFileDialog::Presenter presenter_;
    WeakPtr<ui::Element> element_;
    SharedPtr<ImportFileDialog> dialog_;
    Batch batch_;
    // 파일을 묻고 있는 morph다(None이면 새 morph).
    Name asked_{};
    bool progressWarned_ = false;
};

} // namespace rocks::editor
