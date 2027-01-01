#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/AssetEditing/AssetImporterSwitch.h>

namespace rocks {

class String;

} // namespace rocks

namespace rocks::reflection_text {

struct TextAssignment;

} // namespace rocks::reflection_text

namespace rocks::editor {

// 재임포트할 원본을 어디서 얻는지다.
enum class AssetReimportMode : uint8 {
    // 임포트 기록의 원본이다. 그 파일이 없으면 새 파일을 묻는다.
    Recorded,
    // 늘 새 파일을 묻는다(UE "With New File").
    NewFile,
};

// 편집기가 자기 설정 창에서 고른 임포트 하나다(AssetWindowReimport::Import). 가리키는 것은 부르는
// 동안만 살아 있으면 된다.
struct AssetWindowImport {
    // 원본 파일의 절대 경로다. 비면 임포트 기록의 원본이다.
    StringView source{};
    // 기록한 옵션 위에 덧씌울 값이다.
    Span<const reflection_text::TextAssignment> options{};
    // 임포터와 함께 묶을 편집이다. 비우면 보통 재임포트다.
    AssetImporterSwitch change{};
};

// 에셋 편집기 창 하나의 재임포트다(Docs/Design/MeshEditor 10.13절 — UE
// FReimportManager::ReimportAsync를 부르는 편집기 툴바). host가 창마다 하나 두고
// AssetEditorArgs::reimport로 넘긴다. 창 내용의 release까지 쓴다(그 뒤에는 늘 꺼져 있다). 파일
// 물음· 진행 창·성공 알림·실패 창은 host가 맡으므로 편집기는 명령만 잇는다. 열린 객체를 제자리에서
// 고치고 저장하지 않으며 실행 취소 기록 하나를 남긴다. UI 스레드 전용이다.
//
// 사용 예(편집기 명령):
//   {.execute = Delegate<void()>::CreateLambda([reimport]() noexcept {
//        (void)reimport->Request(AssetReimportMode::Recorded);
//    }),
//    .canExecute = Delegate<bool()>::CreateLambda(
//        [reimport]() noexcept { return reimport->CanReimport(); })}
//
// 사용 예(끝난 뒤 이어서 할 일):
//   (void)reimport->Request(AssetReimportMode::Recorded,
//                           AssetWindowReimport::DoneCallback::CreateLambda(
//                               [weak](bool reimported) noexcept { /* 참이면 이어 간다 */ }));
class AssetWindowReimport {
public:
    // 재임포트가 끝났음을 알린다: 고쳤으면 참, 실패했거나 파일을 고르지 않았으면 거짓이다.
    using DoneCallback = Delegate<void(bool reimported)>;

    // 지금 시작할 수 있는지다: 임포트할 수 있는 세션이고, 이 에셋이 자기 임포트 기록을 가졌거나
    // 기록이 없고 그 타입을 채우는 임포터(AssetImporterInfo::fillsExistingAsset)가 있고, 읽기
    // 전용이 아니고, 앞 재임포트가 끝났다. 매 프레임 물어도 된다.
    virtual bool CanReimport() const noexcept = 0;
    // 재임포트가 도는 중이거나 파일을 묻는 중인지다. 같은 창의 다른 임포트를 그동안 끄는 데 쓴다.
    // release 뒤에는 거짓이다.
    virtual bool IsBusy() const noexcept = 0;
    // 재임포트를 시작한다. 원본이 있으면 돌아오기 전에 끝나고, 파일을 물으면 고른 뒤에 한다. 임포트
    // 기록이 없는 에셋이면 mode와 상관없이 처음 넣을 파일을 묻는다. 시작한
    // 뒤의 실패는 창으로 알리고 여기서는 성공이다. 오류: release 뒤 NotReady, 앞 재임포트가 안 끝남
    // Busy, 그 밖에 CanReimport가 거짓인 까닭 InvalidArgument, 할당 실패.
    //
    // done은 시작한 재임포트가 끝난 뒤(알림이나 실패 창 다음) 한 번 부른다. 그 안에서 다시 청해도
    // 된다. 오류를 돌려주었거나 끝나기 전에 창 내용을 놓았으면 부르지 않는다.
    virtual Result<void> Request(AssetReimportMode mode, DoneCallback&& done = {}) noexcept = 0;
    // 고른 원본과 옵션으로 바로 임포트한다(Docs/Design/Font 17.6절). 파일을 묻지 않고 돌아오기 전에
    // 끝난다. 진행 창·알림·실패 창과 done의 규칙은 Request와 같다. change.importer를 주면
    // CanReimport가 거짓인 기록 없는 에셋에도 넣을 수 있다. 오류: release 뒤 NotReady, 앞
    // 재임포트가 안 끝남 Busy, 임포트할 수 없는 세션이나 읽기 전용 에셋·기록이 없는데
    // change.importer나 source가 빔 InvalidArgument, 재임포트할 수 없는 host Unsupported.
    //
    // 사용 예(설정 창의 Bake 단추):
    //   (void)reimport->Import({.source = file, .options = options,
    //                           .change = {.importer = PrebakedFontImporterName}});
    virtual Result<void> Import(const AssetWindowImport& import,
                                DoneCallback&& done = {}) noexcept {
        (void)import;
        (void)done;
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 임포트 기록의 주 원본 파일을 out에 쓰고 그 파일이 있는지를 exists에 쓴다. 지금 루트로 풀지
    // 못하면 기록된 상대 경로이고, 이 에셋이 자기 임포트 기록을 갖지 않으면 빈 글이다(둘 다
    // exists는 거짓). 디스크를 보므로 매 프레임 부르지 않는다. 오류: release 뒤 NotReady, 기록
    // 읽기의 오류, 할당 실패.
    //
    // 사용 예(메뉴 도움말):
    //   String file(allocator);
    //   bool exists = false;
    //   if (reimport->SourceFile(file, exists) && !file.IsEmpty()) { ... }
    virtual Result<void> SourceFile(String& out, bool& exists) const noexcept = 0;

protected:
    ~AssetWindowReimport() = default;
};

} // namespace rocks::editor
