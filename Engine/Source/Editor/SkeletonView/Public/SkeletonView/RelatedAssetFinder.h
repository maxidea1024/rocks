#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>
#include <SkeletonView/RelatedAssetKind.h>

namespace rocks {

class AssetIndex;
class TypeRegistry;

} // namespace rocks

namespace rocks::editor {

class RelatedAssetHistory;

// 창이 넘기는 자기 에셋의 지금 값이다. 저장하지 않은 변경도 담는다. 없는 것은 null이다.
struct RelatedAssetSubject {
    AssetId asset{};
    TypeId type{};
    // 창의 에셋이 스켈레톤이면 그 에셋이다.
    AssetId skeleton{};
    // 창의 에셋이 미리보기에 쓰는 메시다. 스킨 메시 창은 비운다.
    AssetId previewMesh{};
    // 스킨 메시 창만 채운다.
    AssetId physicsAsset{};

    friend bool operator==(const RelatedAssetSubject&,
                           const RelatedAssetSubject&) noexcept = default;
};

// 관련 에셋 줄의 한 칸이다.
struct RelatedAssetSlot {
    RelatedAssetKind kind = RelatedAssetKind::Skeleton;
    // 칸에 보일 에셋이다. null이 아니다.
    AssetId shown{};
    // 후보의 수다. shown도 센다.
    usize count = 0;

    friend bool operator==(const RelatedAssetSlot&, const RelatedAssetSlot&) noexcept = default;
};

// 창의 에셋과 같은 스켈레톤을 쓰는 에셋을 종류마다 찾는다(Docs/Design/MeshEditor 20.3절). 다른
// 에셋이 쓰는 것은 저장된 의존(에셋 색인)으로 보고 패키지를 열지 않는다. 소유 스레드 전용이다.
//
// 사용 예(프레임마다):
//   auto changed = finder.Refresh(index, types, {.asset = mesh, .type =
//   ObjectTypeIdOf<SkeletalMesh>(),
//                                                .skeleton = skeleton, .physicsAsset = body});
//   if (changed && changed.Value()) {
//       for (const RelatedAssetSlot& slot : finder.Slots()) { ... }
//   }
//
// 수명: history는 이 객체보다 오래 산다.
class ROCKS_SKELETONVIEW_API RelatedAssetFinder final {
public:
    RelatedAssetFinder(Allocator& allocator, const RelatedAssetHistory& history) noexcept
        : allocator_(allocator), history_(history), slots_(allocator), related_(allocator) {
    }

    RelatedAssetFinder(const RelatedAssetFinder&) = delete;
    RelatedAssetFinder& operator=(const RelatedAssetFinder&) = delete;

    // 색인, 기록, subject 가운데 바뀐 것이 있으면 다시 찾는다. 칸이나 후보가 달라졌으면 참이다.
    // 오류: 할당 실패, 타입 조회의 오류. 실패하면 앞 결과가 남고, 재료가 다시 바뀔 때까지 찾지
    // 않는다(그동안은 거짓으로 성공한다).
    Result<bool> Refresh(const AssetIndex& index, TypeRegistry& types,
                         const RelatedAssetSubject& subject) noexcept;

    // 보이는 칸이다(줄의 차례). 후보가 없는 종류는 없다. 다음 Refresh까지 유효하다.
    Span<const RelatedAssetSlot> Slots() const noexcept {
        return slots_.View();
    }

    // asset이 kind 칸의 후보인지다(에셋 선택기의 거르개).
    bool IsRelated(RelatedAssetKind kind, AssetId asset) const noexcept;

private:
    Allocator& allocator_;
    const RelatedAssetHistory& history_;
    Array<RelatedAssetSlot> slots_;
    // 칸의 차례로 이은 후보다. 칸 안에서는 id 순이다.
    Array<AssetId> related_;
    // 마지막에 찾은 재료다.
    RelatedAssetSubject subject_;
    uint64 indexRevision_ = 0;
    uint64 historyNumber_ = 0;
    bool hasSearched_ = false;
};

} // namespace rocks::editor
