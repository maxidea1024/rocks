#pragma once

#include <AssetCooker/CookProcessor.h>
#include <MaterialSchema/MaterialNodeSnapshot.h>
#include <Object/ObjectRegistry.h>

// 번역 입력 모으기의 문맥이다(Docs/Design/MaterialSystem 12.8절 MS3c "번역 입력 모으기"). 쿠킹이면
// 쿠킹 문맥(CookContext)의 Registry·접근 문맥·의존 열기를, 에디터면 열린 패키지 집합의 것을 준다.
//
// 사용 예(쿠킹 처리기):
//   MaterialCookGatherContext gather{context.registry, context.access, context.dependencies,
//                                    &catalog.Nodes()};
namespace rocks {

struct MaterialCookGatherContext {
    ObjectRegistry* registry = nullptr;
    ObjectAccessContext access{};
    // 참조 패키지 열기다(필수 — 에디터는 열린 패키지 집합 위 opener를 준다, 12.8절).
    CookDependencyOpener* opener = nullptr;
    // 에셋 참조 선언을 읽을 노드 스냅숏이다(필수 — 지형 14.6.1절). 쿠킹은 번역에 쓰는 catalog의 것,
    // 그 밖은 그 일을 시작할 때의 MaterialNodeLibrary::Current 하나를 준다. 기본값이
    // 없어 필드 이름을 적는 초기화에서 빠뜨리면 컴파일이 실패한다.
    const material::MaterialNodeSnapshot* nodes;
};

// 부모 참조 asset을 따라가 읽을 객체다. opener가 다른 판을 주면 그것이고(CookDependencyOpener::
// Substitute), opener나 asset이 null이면 asset 그대로다. 오류: Substitute의 오류.
//
// 사용 예:
//   auto parent = FollowMaterialAsset(context.opener, instance.parent.Handle());
inline Result<ObjectHandle> FollowMaterialAsset(CookDependencyOpener* opener,
                                                ObjectHandle asset) noexcept {
    return opener == nullptr || asset.IsNull() ? Result<ObjectHandle>::Success(asset)
                                               : opener->Substitute(asset);
}

} // namespace rocks
