#pragma once

#include <AssetRuntime/AssetTypeHooks.h>
#include <AssetRuntime/BulkData.h>
#include <AssetRuntime/PackageAssetRemap.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ObjectRegistry.h>

// 묶음 복제 문맥이다(Docs/Design/Prefab/31-GroupDuplicate.ko.md 16.39.2절 G1 — Advanced Copy).
// 한 번의 묶음 복제(여러 원본을 한 번에 복제)가 쓰는 remap 표와, 복제 hook이 다른 묶음 원본에서
// 센 값(기록 — 예: prefab 사본의 노드·Entity 대응)을 필요할 때 만들어 담아 둔다. 레벨 사본이
// 묶음 prefab의 인스턴스를 놓으면 그 prefab 사본의 대응으로 본문 값을 바꿔야 하는데, 그 prefab은
// 아직 쓰이지 않았을 수 있으므로 쓰기 차례와 상관없이 원본에서 센다.
//
// 사용 예(세션이 쓰기 구간 동안 쥐고 집합 복제에 넘긴다):
//   AssetDuplicateGroup group(allocator, registry, access, hooks, remapTable, &FindSource, &set,
//                             &ReadSourceBulk);
//   set.Duplicate(..., &group);
//   // 복제 hook 안에서:
//   auto record = context.group->Record(prototype, PrefabDuplicateRecordKind);
//   if (!record) { return Result<void>::Failure(record.Error()); }
//   const auto& prefab = static_cast<const PrefabDuplicateRecord&>(*record.Value());
//
// 수명: 묶음은 표·hook 표·registry보다 짧게 산다. Record가 준 포인터는 묶음이 살아 있는 동안
// 유효하다. 스레드: 한 스레드(에디터 Registry 소유 스레드)에서만 쓴다.
namespace rocks {

// 원본 id로 그 원본 패키지의 열린 대표 객체를 찾는다(세션이 만든다 — G2: 묶음의 원본은 쓰기 전에
// 모두 열려 있다). 열리지 않았으면 NotFound를 돌려준다.
using AssetDuplicateSourceLookup = Result<ObjectHandle> (*)(void* user, AssetId original) noexcept;

// 원본 id 패키지 저장소에서 bulk ref의 byte를 읽는다(세션이 만든다 — 기록 hook은 복제 sink가
// 없으므로 원본 본문을 이 길로 읽는다, 16.39.2절 G1). 돌려준 byte는 그 원본 패키지가 열려 있는
// 동안 유효하다. 열리지 않았으면 NotFound를 돌려준다.
using AssetDuplicateBulkReader = Result<Span<const uint8>> (*)(void* user, AssetId original,
                                                               const BulkDataRef& ref) noexcept;

class ROCKS_ASSETRUNTIME_API AssetDuplicateGroup {
public:
    // table은 원본 → 사본(from 오름차순, 중복 없음 — PackageAssetRemap.h 계약; 표를 만든 쪽이
    // 검사한다)이고 묶음보다 오래 산다. lookup·user는 원본 대표 객체 찾기다. readBulk(기본값 없음,
    // null이면 ReadSourceBulk는 NotFound)는 원본 bulk 읽기이고 user를 같이 쓴다.
    AssetDuplicateGroup(Allocator& allocator, ObjectRegistry& registry,
                        const ObjectAccessContext& access, const AssetTypeHookTable& hooks,
                        Span<const PackageAssetRemap> table, AssetDuplicateSourceLookup lookup,
                        void* user, AssetDuplicateBulkReader readBulk) noexcept;
    AssetDuplicateGroup(const AssetDuplicateGroup&) = delete;
    AssetDuplicateGroup& operator=(const AssetDuplicateGroup&) = delete;
    ~AssetDuplicateGroup() noexcept = default;

    // 묶음 표다(원본 → 사본, from 오름차순).
    Span<const PackageAssetRemap> Table() const noexcept {
        return table_;
    }

    // original이 묶음 원본이면 그 사본 id, 아니면 null id다.
    AssetId CopyOf(AssetId original) const noexcept;

    // original(묶음 원본)의 kind 기록이다. 처음 찾으면 원본 대표 객체 타입의 기록 hook(base 사슬로
    // 가장 가까운 것)을 불러 만들고 담아 두며, 다음부터는 담아 둔 것을 준다. 기록 hook 안에서 다른
    // 원본의 기록을 찾아도 된다(필요할 때 만든다). 오류: 표에 없는 원본 InvalidArgument, 기록 hook
    // 없는 타입 NotFound, 만드는 중에 같은 (원본, kind)를 다시 찾음(순환) Unsupported(Error 로그),
    // 원본 찾기·타입 조회·hook의 오류. 실패한 기록은 담아 두지 않는다(다시 찾으면 다시 만든다).
    Result<const AssetDuplicateRecord*> Record(AssetId original, Guid kind) noexcept;

    // original(묶음 원본)의 열린 대표 객체다(만들 때 받은 찾기 — 복제 hook이 묶음의 다른 원본
    // 타입을 본다, 예: 레벨 사본이 묶음의 다른 레벨 기록을 찾는다). 오류: 표에 없는 원본
    // InvalidArgument, 찾기 오류 그대로(열리지 않음 NotFound).
    Result<ObjectHandle> Source(AssetId original) const noexcept;

    // original(묶음 원본) 패키지의 bulk ref byte다(기록 hook이 원본 본문을 읽는다). 돌려준 byte는
    // 그 원본이 열려 있는 동안 유효하다. 오류: 표에 없는 원본 InvalidArgument, 읽기 길 없음
    // NotFound, 읽기 오류 그대로.
    Result<Span<const uint8>> ReadSourceBulk(AssetId original,
                                             const BulkDataRef& ref) const noexcept;

private:
    struct Entry {
        AssetId original{};
        Guid kind{};
        UniquePtr<AssetDuplicateRecord> record;
        bool building = false;
    };

    // (original, kind) 항목 번호다(없으면 entries_.Size()). 항목 배열은 재귀 중에 늘어 옮겨질 수
    // 있으므로 번호로만 가리킨다.
    usize FindEntry(AssetId original, Guid kind) const noexcept;

    ObjectRegistry* registry_;
    const ObjectAccessContext* access_;
    const AssetTypeHookTable* hooks_;
    Span<const PackageAssetRemap> table_;
    AssetDuplicateSourceLookup lookup_;
    void* user_;
    AssetDuplicateBulkReader readBulk_;
    Array<Entry> entries_;
};

} // namespace rocks
