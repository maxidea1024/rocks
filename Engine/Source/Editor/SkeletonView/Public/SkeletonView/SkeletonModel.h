#pragma once

#include <Animation/BoneBlendProfile.h>
#include <Animation/BoneHierarchy.h>
#include <Animation/Skeleton.h>
#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <SkeletonView/SkeletonExtraRow.h>
#include <SkeletonView/SkeletonItemRef.h>

namespace rocks::editor {

// 항목이 없음을 뜻하는 번호다.
inline constexpr uint32 NoSkeletonItem = NumericLimits<uint32>::Max();

// 부모 본에서 본 소켓의 자리다.
struct SkeletonSocketPlace {
    Vec3d location{};
    Quatd rotation{};
    Vec3d scale = Vec3d::One();

    friend bool operator==(const SkeletonSocketPlace&,
                           const SkeletonSocketPlace&) noexcept = default;
};

// socket의 자리다.
ROCKS_SKELETONVIEW_API SkeletonSocketPlace SocketPlaceOf(const BoneSocket& socket) noexcept;

// 트리의 항목 하나다.
struct SkeletonItem {
    SkeletonItemRef ref{};
    // 부모 항목의 번호다(뿌리면 NoSkeletonItem).
    uint32 parent = NoSkeletonItem;
    // 보일 본 번호다. 스켈레톤의 번호이고, 스켈레톤이 없으면 메시의 번호다. 가상 본은 스켈레톤의
    // 본 다음부터 센다. 스켈레톤에 없는 본과 소켓은 NoSkeletonItem이다.
    uint32 number = NoSkeletonItem;
    // 가상 본의 타깃 본이다.
    Name target{};
    // 스켈레톤에 있는 본의 translation retargeting 방식이다. 방식의 수가 본의 수와 다른 에셋이면
    // 비어 있다.
    Optional<BoneTranslationRetarget> retargetMode{};
    // 메시에 있는 본이다.
    bool inMesh = false;
    // 지금 그리는 LOD가 평가하는 본이다.
    bool required = false;
    // 지금 그리는 LOD에서 이 본이나 자손에 가중치가 있다.
    bool weighted = false;
    // 같은 이름의 소켓이 다른 에셋에도 있다(UE bIsCustomized).
    bool shared = false;
    // 소켓의 자리다(다른 종류는 항등).
    SkeletonSocketPlace place{};
    // 이름의 자리다(SkeletonModel::TextOf가 읽는다).
    uint32 textBegin = 0;
    uint32 textBytes = 0;

    friend bool operator==(const SkeletonItem&, const SkeletonItem&) noexcept = default;
};

// 메시와 스켈레톤의 본·가상 본·소켓을 합친 사본이다(Docs/Design/MeshEditor 17.3절 1). Skeleton 탭의
// 트리와 viewport가 함께 읽는다. 에셋을 붙들지 않는다. 소유 스레드 전용이다.
//
// 항목의 차례는 메시의 본(항목 번호가 곧 메시의 본 번호다), 스켈레톤에만 있는 본, 가상 본, 스켈레톤
// 소켓, 메시 소켓, 쓰는 쪽이 더한 행이다. 본은 언제나 부모가 앞에 있다.
//
// 사용 예:
//   SkeletonModel model(allocator);
//   ROCKS_RETURN_IF_ERROR(model.Build({.meshBones = &mesh.bones,
//                                      .meshSockets = mesh.sockets.View(),
//                                      .skeleton = skeleton, .names = registry.Names()}));
//   for (const uint32 root : model.Roots()) { ... model.ChildrenOf(root) ... }
class ROCKS_SKELETONVIEW_API SkeletonModel final {
public:
    // 가리킨 것은 Build 동안만 읽는다. names는 두 에셋의 이름을 발급한 pool이다. skeleton은 없어도
    // 된다.
    struct Input {
        const BoneHierarchy* meshBones = nullptr;
        Span<const BoneSocket> meshSockets{};
        const Skeleton* skeleton = nullptr;
        NamePool* names = nullptr;
    };

    explicit SkeletonModel(Allocator& allocator) noexcept;

    SkeletonModel(const SkeletonModel&) = delete;
    SkeletonModel& operator=(const SkeletonModel&) = delete;
    SkeletonModel(SkeletonModel&&) noexcept = default;
    SkeletonModel& operator=(SkeletonModel&&) noexcept = default;

    // 두 에셋을 읽어 다시 만든다. LOD 정보를 받기 전이라 메시의 본은 모두 필요하고 가중치가 있는
    // 것으로 본다. 부모 번호가 틀린 본과 부모 본이 없는 소켓은 뿌리에 둔다.
    // 오류: meshBones나 names가 없음 InvalidArgument, 이름을 읽지 못함(pool 오류), 할당 실패.
    // 실패하면 빈 모델이다.
    Result<void> Build(const Input& input) noexcept;

    // 본 아래에 더할 행을 바꾼다. 전에 더한 것은 모두 빠진다. Build하면 없어지므로 다시 준다. 부모
    // 아래에서는 rows의 차례대로 가장 앞에 온다. 항목 번호는 소켓 다음이라 다른 항목의 번호는
    // 그대로다.
    // 오류: 번호가 겹침 InvalidArgument, 할당 실패. 실패하면 빈 모델이다.
    //
    //   const SkeletonExtraRow rows[] = {
    //       {.number = 1, .parent = {.name = hand}, .text = "hand_goal"}};
    //   ROCKS_RETURN_IF_ERROR(model.SetExtras(rows));
    Result<void> SetExtras(Span<const SkeletonExtraRow> rows) noexcept;

    // 그리는 LOD의 본 이름들이다. 가중치가 있는 본의 조상도 가중치가 있는 것으로 본다(UE
    // ActiveBoneIndices). 모르는 이름은 무시한다.
    void SetLodBones(Span<const Name> required, Span<const Name> weighted) noexcept;

    // 소켓 항목 item의 자리를 바꾼다. 다른 값은 그대로다.
    void SetPlace(uint32 item, const SkeletonSocketPlace& place) noexcept {
        items_[item].place = place;
    }

    // 보이는 값이 모두 같은지다.
    bool IsSame(const SkeletonModel& other) const noexcept;
    // 블렌드 프로필 말고 보이는 값이 모두 같은지다(같으면 트리의 행도 같다).
    bool HasSameItems(const SkeletonModel& other) const noexcept;

    Span<const SkeletonItem> Items() const noexcept {
        return items_.View();
    }

    // 뿌리 항목의 번호들이다. 아래의 형제 차례와 같은 차례다.
    Span<const uint32> Roots() const noexcept;

    // item의 자식 번호들이다. 더한 행, 가상 본과 소켓이 앞이고(나중에 만든 것이 먼저), 본은 이름의
    // 앞부분, 끝 숫자, 길이의 차례다(UE FSkeletonTreeBuilder).
    Span<const uint32> ChildrenOf(uint32 item) const noexcept;

    // 부모가 앞에 오게 트리를 깊이 우선으로 훑은 항목 번호들이다.
    Span<const uint32> PreOrder() const noexcept {
        return preOrder_.View();
    }

    // 항목의 이름이다. 다음 Build까지 유효하다.
    StringView TextOf(uint32 item) const noexcept;

    // ref의 항목 번호다(없으면 NoSkeletonItem).
    uint32 Find(const SkeletonItemRef& ref) const noexcept;

    bool HasSkeleton() const noexcept {
        return hasSkeleton_;
    }

    // 스켈레톤의 블렌드 프로필들이다. 스켈레톤이 없으면 비어 있다. 다음 Build까지 유효하다.
    Span<const BoneBlendProfile> BlendProfiles() const noexcept {
        return blendProfiles_.View();
    }

private:
    Result<void> AddMeshBones(const Input& input) noexcept;
    Result<void> AddSkeletonBones(const Input& input) noexcept;
    Result<void> AddVirtualBones(const Input& input) noexcept;
    Result<void> AddSockets(Span<const BoneSocket> sockets, SkeletonItemKind kind,
                            NamePool& names) noexcept;
    // 이름을 담고 찾을 수 있게 항목을 더한다. 같은 종류에 같은 이름이 있으면 먼저 것을 찾는다.
    Result<void> AddItem(SkeletonItem item, NamePool& names) noexcept;
    // 글 text와 함께 항목을 더한다. 찾을 수 있게 하지는 않는다.
    Result<void> AddRow(SkeletonItem item, StringView text) noexcept;
    Result<void> AddExtra(const SkeletonExtraRow& row) noexcept;
    // 이름이 name인 본이나 가상 본이다(없으면 NoSkeletonItem).
    uint32 FindJoint(Name name) const noexcept;
    Result<void> LinkChildren() noexcept;
    Result<void> OrderItems() noexcept;
    void Clear() noexcept;

    HashMap<Name, uint32>& IndexOf(SkeletonItemKind kind) noexcept;
    const HashMap<Name, uint32>& IndexOf(SkeletonItemKind kind) const noexcept;

    Array<SkeletonItem> items_;
    // 자식 번호를 부모 차례로 이은 것이다. 끝 묶음(부모 번호 = 항목 수)이 뿌리다.
    Array<uint32> children_;
    // 부모마다 children_의 시작이다(항목 수 + 2개).
    Array<uint32> childBegin_;
    Array<uint32> preOrder_;
    String text_;
    HashMap<Name, uint32> bones_;
    HashMap<Name, uint32> virtualBones_;
    HashMap<Name, uint32> skeletonSockets_;
    HashMap<Name, uint32> meshSockets_;
    // 더한 행의 글이다. 다시 더할 때 이것만 비운다.
    String extraText_;
    // 더한 행의 번호마다 항목 번호다.
    HashMap<uint32, uint32> extras_;
    // 더한 행을 뺀 항목의 수다.
    usize assetItems_ = 0;
    Array<BoneBlendProfile> blendProfiles_;
    bool hasSkeleton_ = false;
};

} // namespace rocks::editor
