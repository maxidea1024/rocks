#pragma once

#include <AssetCooker/CookProcessor.h>
#include <AssetDatabase/AssetImporter.h>

// 머티리얼 임포터의 의존 열기다(Docs/Design/MaterialSystem 6.12절 개정 56 — `.rmaterial` 임포터와
// 교환 머티리얼 임포터가 함께 쓴다). 참조 동기화(SyncMaterialReferences)·소스 모으기가 쓰는
// CookDependencyOpener를 임포트 문맥 위에 둔다: AssetImportContext::OpenAsset이 준 대표 객체의
// 패키지를 돌려준다. 참조 모으기는 열지 못한 참조를 건너뛰므로, 처음 열지 못한 참조를 missing에
// 남기고(영어 Log) 임포터가 MissingDependency로 실패를 정한다.
//
// 사용 예:
//   MaterialImportDependencyOpener opener(context);
//   const MaterialCookGatherContext gather{&context.Registry(), context.Access(), &opener,
//                                          &catalog.Nodes()};
//   if (auto synced = SyncMaterialReferences(gather, asset, changed); !synced) { return synced; }
//   if (!(opener.missing == AssetId{})) { /* MissingDependency */ }
//
// 스레드: 임포트 문맥의 Registry 소유 스레드 전용이다. 수명: context보다 오래 쓰지 않는다.
namespace rocks {

class ROCKS_MATERIALCOOK_API MaterialImportDependencyOpener final : public CookDependencyOpener {
public:
    explicit MaterialImportDependencyOpener(AssetImportContext& context) noexcept
        : context_(context) {
    }

    // id의 대표 객체 패키지다. 열 수 없으면 그 오류(failure는 MissingDependency·related = id)이고
    // 처음 것이면 missing에 남긴다.
    Result<ObjectHandle> Open(AssetId id, AssetDiagnostic* failure) noexcept override;

    // 처음 열지 못한 참조다(없으면 null).
    AssetId missing{};

private:
    AssetImportContext& context_;
};

} // namespace rocks
