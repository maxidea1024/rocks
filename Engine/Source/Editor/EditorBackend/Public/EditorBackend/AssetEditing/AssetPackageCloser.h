#pragma once

#include <Core/Result.h>
#include <Object/AssetId.h>

// 에셋 세션이 삭제 전에 열린 패키지를 닫을 때 부르는 쪽이다(Docs/Design/RocksStrata/
// 22-AssetBrowser.ko.md 22.3절 열린 패키지). 셸이 건다 — 에셋 문서가 있으면 문서를 닫고
// (AssetEditing::ClosePackage) 자동 저장 기록을 잊는다(AutosaveService::ForgetPackage). 걸지 않으면
// 세션이 집합 상태로 직접 닫는다.
//
// 사용 예:
//   class ShellCloser final : public AssetPackageCloser {
//       Result<void> ClosePackage(AssetId id, bool discard) noexcept override {
//           if (auto closed = editing.ClosePackage(id, discard); !closed) { return closed; }
//           autosave.ForgetPackage(id);
//           return Result<void>::Success();
//       }
//   };
//   session.SetPackageCloser(&closer);
//
// 계약: ClosePackage 안에서 세션 조작(Rename·Move·Delete·Duplicate·Undo·Redo·BeginGroup)을 부르지
// 않는다(되돌리기 중 기록부 포인터가 무효가 된다 — ST8a5a 리뷰).
namespace rocks::editor {

class AssetPackageCloser {
public:
    // 열린 패키지 id를 집합에서 닫는다. discard가 거짓인데 저장하지 않은 편집이 있으면 닫지 않고
    // Busy다. 그 밖에 닫지 못하면(열린 Transaction·끌기 중 Busy 등) 그 오류다 — 세션은 삭제를
    // 거부한다. 성공하면 id는 집합에 없어야 한다.
    virtual Result<void> ClosePackage(AssetId id, bool discard) noexcept = 0;

protected:
    ~AssetPackageCloser() = default;
};

} // namespace rocks::editor
