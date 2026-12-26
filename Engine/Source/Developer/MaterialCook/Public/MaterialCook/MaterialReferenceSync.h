#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Material/MaterialReferenceTables.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialCook/MaterialCookSources.h>

// 머티리얼의 참조 표다(Docs/Design/MaterialSystem 12.8절 "참조 동기화"·"참조 표를 다시 만드는 쿠킹"
// — UE FMaterialCachedExpressionData::ReferencedTextures). Material의 Hard 필드 referencedTextures·
// parameterCollections·subsurfaceProfiles·referencedSparseVolumeTextures·toonProfiles와 레이어
// 스택을 덮은 인스턴스의 layer… 필드는 그래프와 함수·레이어 닫힘이 닿는 에셋이다. artifact의
// 번호는 이 표의 위치다. 쿠킹은 표를 늘 그래프에서 다시 만든다. 저장된 필드는 색인의 의존
// 기록이고, 함수가 바뀐 뒤 다시 저장하지 않으면 뒤처진다.
//
// 사용 예(저장 명령·에디터 컴파일):
//   bool changed = false;
//   if (auto synced = SyncMaterialReferences(gather, materialHandle, changed); !synced) { ... }
//   if (changed) { packages.MarkDirty(id); }
namespace rocks {

// 다시 만든 참조 표다(CollectMaterialReferenceTables).
struct MaterialCookReferenceTables {
    explicit MaterialCookReferenceTables(Allocator& allocator) noexcept
        : all(allocator), own(allocator) {
    }

    // object의 번호 공간이다(루트의 표 ++ 사슬 인스턴스의 몫).
    MaterialReferenceTables all;
    // object의 필드에 드는 몫이다(Material이면 all과 같고, 레이어 스택을 덮지 않은 인스턴스면
    // 빈다).
    MaterialReferenceTables own;
};

// object(Material 또는 MaterialInstance)의 참조 표를 그래프에서 다시 만든다. 루트의 그래프가 닿는
// 것((역할, AssetId) 순 — 텍스처 다음 atlas, 중복 없음, 열지 못한 참조는 뺀다) 뒤에, 루트 쪽부터
// 레이어 스택을 덮은 인스턴스마다 앞의 표에 없는 것을 잇는다. 저장된 필드는 읽지 않는다. gathered는
// object의 번역 입력을 모은 결과다(있으면 그 단계를 다시 모으지 않는다, null 허용).
//
// 사용 예(쿠킹):
//   MaterialCookReferenceTables tables(allocator);
//   if (auto done = CollectMaterialReferenceTables(gather, asset, &sources, tables); !done) { ... }
//
// 오류: registry나 object가 null이면 InvalidArgument, Material·MaterialInstance가 아니면
// TypeMismatch, 부모 없음 NotFound, 사슬 초과 CorruptData(Error Log), 유효 스택·모으기 오류, 할당
// 실패. 에디터 데이터 없는 빌드에서는 Unsupported다(그래프가 없다).
ROCKS_MATERIALCOOK_API Result<void>
CollectMaterialReferenceTables(const MaterialCookGatherContext& context, ObjectHandle object,
                               const MaterialCookSources* gathered,
                               MaterialCookReferenceTables& out) noexcept;

// object의 참조 필드를 own과 맞바꾼다(own에는 전의 값이 남는다 — 두 번 부르면 되돌아온다). 쿠킹이
// 패키지를 쓰는 동안만 다시 만든 표를 넣을 때 쓴다. changed는 필드가 바뀌었는가다. object의 쓰기
// borrow가 없어야 한다. 오류: registry가 null이면 InvalidArgument, Material·MaterialInstance가
// 아니면 TypeMismatch, Registry 참조 변경 오류, 할당 실패. 실패하면 필드의 일부만 바뀌었을 수 있다.
ROCKS_MATERIALCOOK_API Result<void>
ExchangeMaterialReferences(const MaterialCookGatherContext& context, ObjectHandle object,
                           MaterialReferenceTables& own, bool& changed) noexcept;

// material의 필드를 다시 만든 표로 바꾼다. changed는 필드가 바뀌었는가다. 오류: material이
// Material이 아니면 TypeMismatch, CollectMaterialReferenceTables·ExchangeMaterialReferences의 오류.
ROCKS_MATERIALCOOK_API Result<void> SyncMaterialReferences(const MaterialCookGatherContext& context,
                                                           ObjectHandle material,
                                                           bool& changed) noexcept;

// 인스턴스 레이어 참조 동기화다(12.10절 MS7a 5항). overridesLayerStack인 instance의 layer… 필드를
// 다시 만든 자기 몫으로 바꾸고, 아니면 비운다(부모를 읽지 않는다). 인스턴스를 만들거나 고치는
// 쪽(Unreal 교환 인스턴스 임포트·에디터 저장)이 부른다. changed는 필드가 바뀌었는가다. 오류:
// instance가 MaterialInstance가 아니면 TypeMismatch, CollectMaterialReferenceTables·
// ExchangeMaterialReferences의 오류.
//
// 사용 예:
//   bool changed = false;
//   if (auto synced = SyncMaterialInstanceReferences(gather, instance, changed); !synced) { ... }
ROCKS_MATERIALCOOK_API Result<void>
SyncMaterialInstanceReferences(const MaterialCookGatherContext& context, ObjectHandle instance,
                               bool& changed) noexcept;

} // namespace rocks
