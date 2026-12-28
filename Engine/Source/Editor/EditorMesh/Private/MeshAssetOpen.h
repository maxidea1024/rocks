#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {
class EditorPackageSet;
} // namespace rocks

namespace rocks::editor {

// 메시 편집에 쓸 다른 에셋(값을 가져올 메시, LOD 설정)을 연다(이미 열렸으면 그대로다). 돌려주는
// 것은 그 대표 객체다. 여는 동안의 진단은 Warning으로 남긴다. 오류: 패키지 열기의 오류, 대표 객체가
// 없음 NotFound.
//
// 사용 예:
//   auto mesh = OpenMeshAsset(allocator, session.Packages(), asset);
Result<ObjectHandle> OpenMeshAsset(Allocator& allocator, EditorPackageSet& packages,
                                   AssetId asset) noexcept;

} // namespace rocks::editor
