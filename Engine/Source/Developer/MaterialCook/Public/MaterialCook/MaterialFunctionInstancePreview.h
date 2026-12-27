#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

// 함수 인스턴스를 보이는 임시 머티리얼 인스턴스다(Docs/Design/MaterialEditor 15.7절 MED120 — UE의
// 함수 인스턴스 편집기도 임시 머티리얼과 임시 인스턴스로 보이고 편집한다).
namespace rocks {

struct FunctionInstancePreviewDesc {
    // 합칠 함수 인스턴스다. 가까운 것이 앞이다(MaterialFunctionChain::Instances의 한 부분).
    Span<const ObjectHandle> instances;
    // 만들 인스턴스의 부모다. 사슬 끝 함수의 임시 머티리얼(BuildFunctionPreviewMaterial)이거나 그
    // 머티리얼의 임시 인스턴스다.
    ObjectHandle parent;
    // 임시 머티리얼의 AssetId다. 함수에 바로 든 파라미터의 키가 이것을 소유 에셋으로 갖는다.
    AssetId root;
};

// material(MaterialInstance)을 desc.instances의 override를 합친 인스턴스로 채운다. 전에 있던
// override는 지운다. 같은 파라미터는 가까운 인스턴스의 값이 이긴다. None으로 덮은 텍스처는 실행이
// 건너뛰므로 그 뒤에 텍스처로 덮은 인스턴스가 있으면 그 값이다. 함수 인스턴스는 바꾸지 않는다.
// 호출 안 파라미터의 키는 그 호출이 지금 부르는 함수를 소유 에셋으로 갖는다(번역이 만드는 목록의
// 키와 같다). 여러 겹의 호출이면 안쪽 함수의 패키지를 opener로 연다.
//
// 사용 예(부모 함수 인스턴스를 합친 층과 편집하는 인스턴스의 층):
//   const Span<const ObjectHandle> all = chain.Instances();
//   auto done = BuildFunctionInstancePreview(gather, {all.Slice(1), rootMaterial, id}, ancestors);
//   if (done) { done = BuildFunctionInstancePreview(gather, {all.Left(1), ancestors, id}, leaf); }
//
// 스레드: Registry 소유 스레드 전용이다. 오류: registry나 parent가 null이면 InvalidArgument, 타입이
// 다르면 TypeMismatch, Registry 조회·참조 변경 오류, 할당 실패. 실패하면 material의 내용은 정해지지
// 않는다(버리거나 다시 채운다). 에디터 데이터 없는 빌드에서는 Unsupported다.
ROCKS_MATERIALCOOK_API Result<void>
BuildFunctionInstancePreview(const MaterialCookGatherContext& context,
                             const FunctionInstancePreviewDesc& desc,
                             ObjectHandle material) noexcept;

} // namespace rocks
