#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Lifetime/ModuleLease.h>
#include <Core/Result.h>
#include <EditorFramework/Shell/AssetCreateArgs.h>
#include <EditorFramework/Shell/AssetKindToken.h>
#include <Object/AssetId.h>

namespace rocks {

struct TerrainSettings;

namespace editor {

class AssetKindRegistry;
class EditorAssetSession;
class EditorNotifications;
class ShellExtensions;

} // namespace editor

// 지형 layer info의 에셋 종류다(Docs/Design/RocksStrata 33.12절 16 — UE Landscape Layer Info).
// 이름, 그림과 함께 만들기 메뉴의 항목을 준다. 새 에셋의 내용은 TerrainLayerInfoAssets가 채우고
// layer 이름은 지은 에셋 이름이다.
//
// 사용 예(모듈 Startup):
//   if (auto added = layerInfoKind_.Register(shell->AssetKinds(), shell->Extensions(),
//                                            shell->Notifications(), context.Lease());
//       !added) { ... }
//
// 수명: 받은 셸 객체들보다 먼저 Release한다. 편집기 UI 스레드 전용이다.
class TerrainLayerInfoKind final {
public:
    // 종류를 등록한다. 오류: 이미 등록된 타입 AlreadyExists, 할당 실패.
    Result<void> Register(editor::AssetKindRegistry& kinds, editor::ShellExtensions& extensions,
                          editor::EditorNotifications& notifications,
                          const ModuleLease& lease) noexcept;

    // 등록을 놓는다. 여러 번 불러도 된다.
    void Release() noexcept;

    // args의 경로에 layer info를 만든다. settings가 null이면 타입의 기본값을 쓴다. 차 있는 경로는
    // args.choice를 따른다. 오류: FindFreePath와 TerrainLayerInfoAssets::CreateAt의 것.
    static Result<AssetId> Create(editor::EditorAssetSession& session,
                                  const TerrainSettings* settings,
                                  const editor::AssetCreateArgs& args) noexcept;

private:
    editor::AssetKindToken token_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
