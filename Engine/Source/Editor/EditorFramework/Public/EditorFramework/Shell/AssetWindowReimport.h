#pragma once

#include <Base/Types.h>
#include <Core/Result.h>

namespace rocks::editor {

// 재임포트할 원본을 어디서 얻는지다.
enum class AssetReimportMode : uint8 {
    // 임포트 기록의 원본이다. 그 파일이 없으면 새 파일을 묻는다.
    Recorded,
    // 늘 새 파일을 묻는다(UE "With New File").
    NewFile,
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
class AssetWindowReimport {
public:
    // 지금 시작할 수 있는지다: 임포트할 수 있는 세션이고, 이 에셋이 자기 임포트 기록을 가졌고, 읽기
    // 전용이 아니고, 앞 재임포트가 끝났다. 매 프레임 물어도 된다.
    virtual bool CanReimport() const noexcept = 0;
    // 재임포트를 시작한다. 원본이 있으면 돌아오기 전에 끝나고, 파일을 물으면 고른 뒤에 한다. 시작한
    // 뒤의 실패는 창으로 알리고 여기서는 성공이다. 오류: release 뒤 NotReady, 앞 재임포트가 안 끝남
    // Busy, 그 밖에 CanReimport가 거짓인 까닭 InvalidArgument, 할당 실패.
    virtual Result<void> Request(AssetReimportMode mode) noexcept = 0;

protected:
    ~AssetWindowReimport() = default;
};

} // namespace rocks::editor
