#pragma once

#include <EditorFramework/Shell/AssetKindToken.h>

#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks::editor {

class AssetKindRegistry;
class EditorNotifications;
class ShellExtensions;

// 에셋 종류 "Skeletal Mesh LOD Settings"를 Asset Browser에 올린다(Docs/Design/MeshAnimationAssets
// 6.9.4절 1). New Asset의 Animation 묶음에서 만들 수 있고, 새 에셋은 LOD 넷의 기본값을 가진다. 여는
// 창은 일반 속성 창이다. notifications가 null이면 만들기의 실패는 로그에만 남는다. 셸 재료는 토큰을
// 놓을 때까지 산다. 소유 스레드 전용이다.
//
// 사용 예:
//   auto kind = RegisterSkeletalMeshLodSettingsKind(allocator, extensions, kinds, notifications,
//                                                   lease);
//   if (!kind) { return Result<void>::Failure(kind.Error()); }
//   lodSettingsKind_ = Move(kind.Value());
//
// 오류: 이미 등록된 종류 AlreadyExists, 할당의 오류.
Result<AssetKindToken> RegisterSkeletalMeshLodSettingsKind(Allocator& allocator,
                                                           ShellExtensions& extensions,
                                                           AssetKindRegistry& kinds,
                                                           EditorNotifications* notifications,
                                                           const ModuleLease& lease) noexcept;

} // namespace rocks::editor
