#pragma once

#include "../AssetObject.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Base/Guid.h>
#include <Core/Result.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <EditorBackend/GraphEditing/GraphBinding.h>
#include <Meta/GeneratedType.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>
#include <Object/NativeClass.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

// 미리 보기가 에셋에서 읽는 것이다.
struct AnimationPreviewAssetValue {
    // 에셋의 스켈레톤이다. 없으면 빈 id다.
    AssetId skeleton{};
    // 에셋에 적어 둔 메시다. 없으면 빈 id다.
    AssetId mesh{};
};

// 미리 보기가 에셋의 스켈레톤과 previewMesh를 읽고 쓰는 함수 묶음이다(Docs/Design/AnimationBlend
// 10.11.1절). 애니메이션 에셋마다 타입은 다르지만 두 필드의 이름과 타입은 같다.
//
// 사용 예(창):
//   panel->Build({.asset = AnimationPreviewAssetOf<AnimationGraph>(), ...});
struct AnimationPreviewAsset {
    // 에셋의 타입이다.
    TypeId type{};
    // 스켈레톤이 없는 에셋이다(IK Rig). 어떤 스켈레탈 메시든 보이고, 화면의 메시는 늘 에셋에 적힌
    // 것이다. read는 스켈레톤을 비워 둔다.
    bool anySkeleton = false;
    // previewMesh 필드의 id다. 실행 취소가 이 필드만 되돌린다.
    Guid meshField{};
    // out을 채운다. 오류: 객체를 읽는 오류, 스켈레톤의 에셋을 찾지 못함(메시는 채웠다).
    Result<void> (*read)(EditorPackageSet& packages, ObjectHandle object,
                         AnimationPreviewAssetValue& out) noexcept = nullptr;
    // 편집 명령 안에서 부른다. 오류: 객체를 쓰는 오류.
    Result<void> (*write)(EditorPackageSet& packages, ObjectHandle object,
                          AssetId mesh) noexcept = nullptr;
};

namespace animation_preview_asset {

template <class Asset>
Result<void> Read(EditorPackageSet& packages, ObjectHandle object,
                  AnimationPreviewAssetValue& out) noexcept {
    return ReadObject<Asset>(packages.Registry(), packages.Access(), object,
                             [&packages, &out](const Asset& asset) noexcept {
                                 out.mesh = asset.previewMesh.asset;
                                 out.skeleton = {};
                                 const ObjectHandle skeleton = asset.skeleton.Handle();
                                 if (skeleton.IsNull()) {
                                     return Result<void>::Success();
                                 }

                                 auto owner = AssetOfObject(packages, skeleton);
                                 if (!owner) {
                                     return Result<void>::Failure(owner.Error());
                                 }

                                 out.skeleton = owner.Value();
                                 return Result<void>::Success();
                             });
}

template <class Asset>
Result<void> Write(EditorPackageSet& packages, ObjectHandle object, AssetId mesh) noexcept {
    return WriteObject<Asset>(
        packages.Registry(), packages.Access(), object,
        [mesh](Asset& asset) noexcept { return asset.previewMesh.TryAssign(mesh, {}); });
}

} // namespace animation_preview_asset

// Asset의 함수 묶음이다. 쓰는 곳은 Asset의 .generated.h도 include한다.
template <class Asset>
AnimationPreviewAsset AnimationPreviewAssetOf() noexcept {
    return {.type = ObjectTypeIdOf<Asset>(),
            .meshField = detail::FindDeclaredFieldId(GeneratedType<Asset>::Schema(), "previewMesh"),
            .read = &animation_preview_asset::Read<Asset>,
            .write = &animation_preview_asset::Write<Asset>};
}

} // namespace rocks::editor
