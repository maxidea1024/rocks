#pragma once

#include <AnimationGraph/AnimationNodeAsset.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class ObjectRegistry;
struct ObjectAccessContext;

// 에셋 객체에서 실행 자료를 만든다. 그래프를 읽을 때 에셋마다 한 번 부른다. 성공하면 비어 있지
// 않은 것을 준다. 스레드: registry의 소유 스레드.
using AnimationReadNodeAssetFn = Result<SharedPtr<const AnimationNodeAsset>> (*)(
    ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle asset,
    Allocator& allocator) noexcept;

// 노드의 속성 가운데 다른 모듈의 에셋을 고르는 칸이다(AnimationNodeType::assetFields —
// Docs/Design/AnimationGraph 22.1절). 노드는 ReadReference(field, NodeAsset)로 번호를 받고,
// AnimationBindContext::NodeAsset으로 실행 자료를 읽는다.
//
//   constexpr AnimationNodeAssetField IkRigFields[] = {
//       {"rig", &TypeIdOf<IkRig>, &ReadIkRigNodeAsset},
//   };
struct AnimationNodeAssetField {
    // 속성 struct의 AssetId 필드다. 편집기에서 고르려면 필드에 Edit과 AllowedTypes를 적는다.
    StringView field;
    // 고를 수 있는 에셋의 타입이다. 파생 타입은 받지 않는다. 타입이 같은 칸은 노드가 달라도 read가
    // 같아야 한다.
    TypeId (*assetType)() noexcept = nullptr;
    AnimationReadNodeAssetFn read = nullptr;
};

} // namespace rocks
