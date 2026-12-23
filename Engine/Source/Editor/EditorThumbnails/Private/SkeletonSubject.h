#pragma once

#include <Core/Result.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>

namespace rocks {

class AssetIndex;

} // namespace rocks

// 스켈레톤과 애니메이션의 썸네일에 놓을 메시를 색인에서 찾는다(Docs/Design/RocksStrata 52.4절 14).
// 파일을 읽지 않는다. 찾지 못하면 빈 id다. 색인을 바꾸는 스레드(UI 스레드)에서 부른다.
namespace rocks::editor {

// asset을 Hard로 가리키는 type 에셋 가운데 경로 순으로 첫째다. 오류: 할당 실패.
Result<AssetId> FindFirstUser(const AssetIndex& index, AssetId asset, TypeId type) noexcept;

// asset이 Hard로 가리키는 type 에셋 가운데 첫째다(저장 순서). 오류: asset이 색인에 없음 NotFound,
// 같은 id가 둘 AlreadyExists, 할당 실패.
Result<AssetId> FindFirstDependency(const AssetIndex& index, AssetId asset, TypeId type) noexcept;

// skeleton을 쓰는 스킨 메시다. 여럿이면 경로 순으로 첫째다(UE USkeleton::FindCompatibleMesh).
// 오류는 FindFirstUser와 같다.
Result<AssetId> FindSkeletonMesh(const AssetIndex& index, AssetId skeleton) noexcept;

// clip의 스켈레톤을 쓰는 스킨 메시다. 오류는 FindFirstDependency와 같다.
Result<AssetId> FindClipMesh(const AssetIndex& index, AssetId clip) noexcept;

} // namespace rocks::editor
