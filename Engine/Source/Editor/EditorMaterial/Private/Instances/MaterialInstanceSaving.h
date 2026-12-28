#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorFramework/Shell/ShellPathDialogArgs.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>

namespace rocks::ui {

class Element;

} // namespace rocks::ui

namespace rocks::editor {

class AssetEditorWindow;
class EditorAssetSession;
class ShellAssetBrowsing;
struct NewMaterialInstanceArgs;

// 새 인스턴스의 경로를 묻고 결과를 알리는 창의 서비스다(Docs/Design/MaterialEditor 15.5절 15).
// 인스턴스 창의 Save Sibling·Save Child와 머티리얼 창의 Save Child가 함께 쓴다. window가 없으면
// 알리지 않는다. browsing은 알림보다 오래 산다.
//
// 사용 예:
//   const MaterialInstanceSaving saving{.assets = assets, .browsing = browsing, .window = window};
//   (void)AskMaterialInstancePath(allocator, saving, *element, material, failed,
//       PathDialogCallback::CreateLambda([...](StringView path) noexcept {
//           ShowMaterialInstanceSaved(allocator, saving,
//               SaveNewMaterialInstance(allocator, *assets, {.path = path, .parent = material}),
//               path, failed);
//       }));
struct MaterialInstanceSaving {
    EditorAssetSession* assets = nullptr;
    ShellAssetBrowsing* browsing = nullptr;
    AssetEditorWindow* window = nullptr;
};

// 저장하지 못했다는 알림의 제목이다.
Text MaterialInstanceSaveFailedText(bool isFunction) noexcept;

// base의 이름과 폴더에서 시작해 owner의 창 위에서 경로를 묻고, 정하면 onChosen을 부른다. 실패는
// failed로 알리고 로그를 남긴다. 오류: 재료가 없거나 이미 묻는 중 NotReady(알리지 않는다),
// SuggestMaterialInstancePath와 ShellAssetBrowsing::OpenPathDialog의 오류.
Result<void> AskMaterialInstancePath(Allocator& allocator, const MaterialInstanceSaving& saving,
                                     const ui::Element& owner, AssetId base, const Text& failed,
                                     PathDialogCallback&& onChosen) noexcept;

// 물은 경로를 쓸 수 있는지 본다. 다른 이름으로 조용히 만들지 않는다. 오류: 차 있으면 AlreadyExists.
Result<void> CheckNewMaterialInstancePath(EditorAssetSession& session, StringView path,
                                          AssetOperationReport& report) noexcept;

// 경로가 비어 있으면 인스턴스를 만든다. 실패는 로그를 남긴다. 오류: 위의 오류,
// CreateMaterialInstance의 오류.
Result<AssetId> SaveNewMaterialInstance(Allocator& allocator, EditorAssetSession& session,
                                        const NewMaterialInstanceArgs& args) noexcept;

// 만든 결과를 알린다. 성공 알림은 새 에셋을 Asset Browser에서 보이는 링크를 갖는다.
void ShowMaterialInstanceSaved(Allocator& allocator, const MaterialInstanceSaving& saving,
                               const Result<AssetId>& made, StringView path,
                               const Text& failed) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
