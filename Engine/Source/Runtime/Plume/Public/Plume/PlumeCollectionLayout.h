#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Plume/PlumeCollectionLayoutEntry.h>
#include <Plume/PlumeCollectionMaterialLink.h>

namespace rocks {

class PlumeParameterCollection;

// 매개변수 컬렉션 자산 하나의 매개변수 배치다(Docs/Design/Plume/12-GameplayIntegration/
// 12.12-Pu11a2CollectionRuntime.ko.md 12.12.3절). 만든 뒤 바뀌지 않고 SharedPtr<const>로 나눠
// 쓴다. 값은 PlumeCollectionStore가 갖는다.
//
// 사용 예:
//   auto layout = PlumeCollectionLayout::Make(allocator, collection, asset, names);
//   if (!layout) { /* 잘못된 컬렉션 — Error 로그가 남았다 */ }
//   const int32 strength = layout.Value()->Find("Strength");   // "NPC.<ns>.Strength"
//
// 스레드: 만든 뒤에는 읽기만 하므로 여러 스레드에서 읽을 수 있다.
class ROCKS_PLUME_API PlumeCollectionLayout {
public:
    // collection(id asset)의 레이아웃을 만든다. 이름·타입 원문은 names(자산을 읽은 registry의
    // pool)에서 읽는다.
    //
    // 검사(어기면 CorruptData와 자산 id·어긴 규칙을 담은 Error 로그): namespace가 비었거나 '.'를
    // 담음, 매개변수 이름이 "NPC.<namespace>."(ASCII 대소문자 무시)로 시작하지 않거나 그 뒤가 빔,
    // 이름 겹침(대소문자 무시), static 매개변수, 저장 형식 검사(PlumeCheckStoredParameter — 모르는
    // 타입·값 byte 수·bool·enum 값), 객체 표 수가 Object·DataPort 매개변수 수와 다름.
    // 그 밖의 오류: 이름 읽기 실패(그 pool의 오류), OutOfMemory.
    static Result<SharedPtr<const PlumeCollectionLayout>>
    Make(Allocator& allocator, const PlumeParameterCollection& collection, AssetId asset,
         NamePool& names) noexcept;

    AssetId Asset() const noexcept;
    // namespace다(NPC. 없이, 자산 철자).
    StringView Namespace() const noexcept;
    Span<const PlumeCollectionLayoutEntry> Entries() const noexcept;
    // 값 byte 전체의 기본값이다(컬렉션 매개변수 값 — 기본 인스턴스는 입히지 않았다).
    Span<const uint8> Defaults() const noexcept;
    // 컬렉션 객체 표(parameterObjects)다. 약한 handle이다.
    Span<const ObjectHandle> DefaultObjects() const noexcept;
    // 값 byte 전체 크기다.
    usize ValueBytes() const noexcept;

    // 이름의 entry 번호다(UE ConditionalAddFullNamespace). 이름이 "NPC.<namespace>."로 시작하면
    // (ASCII 대소문자 무시) 그대로, 아니면 붙여서 찾는다. 비교는 ASCII 대소문자를 무시한다(Name
    // 규칙 — PUD527). 없으면 −1이다.
    int32 Find(StringView name) const noexcept;

    // 이름·타입·offset 목록이 같은가(자산 새 판에서 저장소 제자리 갱신을 가른다 — 12.12.8절).
    // 머티리얼 연결은 보지 않는다.
    bool SameShape(const PlumeCollectionLayout& other) const noexcept;

    // base와 같은 배치에 머티리얼 파라미터 컬렉션 연결 표를 얹은 새 레이아웃이다(Docs/Design/
    // Plume/12-GameplayIntegration/12.13-Pu11a3MaterialCollectionLink.ko.md 12.13.4절). links는
    // PlumeLinkMaterialCollection의 결과(항목 순서)다. material이 비면 연결이 없는 레이아웃이다.
    // 오류: links의 항목 번호가 범위 밖이거나 겹치거나 순서가 아니거나, 항목 타입이 Float(scalar)·
    // Color(vector)가 아니면 InvalidArgument, OutOfMemory.
    static Result<SharedPtr<const PlumeCollectionLayout>>
    WithMaterialLinks(Allocator& allocator, const PlumeCollectionLayout& base, AssetId material,
                      Span<const PlumeCollectionMaterialLink> links) noexcept;

    // 따라갈 머티리얼 파라미터 컬렉션이다(연결이 없으면 빈 id).
    AssetId MaterialCollection() const noexcept;
    // 머티리얼 연결 표다(항목 순서).
    Span<const PlumeCollectionMaterialLink> MaterialLinks() const noexcept;
    // 항목이 머티리얼 값으로 정해지는가(그 이름의 Set은 거절된다 — PUD520). 전제: entry < 항목 수.
    bool IsDriven(usize entry) const noexcept;

    explicit PlumeCollectionLayout(Allocator& allocator) noexcept;

private:
    AssetId asset_;
    String namespace_;
    Array<PlumeCollectionLayoutEntry> entries_;
    Array<uint8> defaults_;
    Array<ObjectHandle> defaultObjects_;
    AssetId materialCollection_;
    Array<PlumeCollectionMaterialLink> materialLinks_;
    // 항목마다 연결 여부다(연결이 없으면 비어 있다).
    Array<bool> driven_;
};

} // namespace rocks
