#pragma once

#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Prefab/PrefabAsset.h>
#include <PrefabEditor/PrefabAssetHooks.h>
#include <WorldBody/WorldBody.h>

// prefab 본문을 임시 Registry에 올려 다시 인코딩하는 hook의 공용 부품이다(복제 —
// Docs/Design/Prefab/26-Pf7fDuplicate.ko.md 16.34.2절, 제자리 문구 재발급 — Docs/Design/
// Localization 7.3절 "LZ5c3e2b1 구현 규칙" e2b1b2 — 둘이 같이 쓴다).
namespace rocks::prefab_editor_detail {

// 다시 인코딩할 때 Component 노드의 NodeGuid를 원본 nodeInfo에서 찾는다(해석한 노드 handle → 노드
// 번호 — 본문 노드 순서). Lookup은 원본 값(옛 revision 대조·제자리 재발급), LookupCopy는 사본
// 값(16.34.2절 D1)이다. user는 이 객체이고 EncodePrefabBody가 돌아올 때까지 살아 있어야 한다.
//
// 사용 예:
//   PrefabBodyNodeGuids guids(allocator);
//   guids.info = info.View();
//   if (auto indexed = guids.Build(stage->Nodes()); !indexed) { return indexed; }
//   const PrefabNodeGuids lookup{&PrefabBodyNodeGuids::Lookup, &guids};
struct PrefabBodyNodeGuids {
    explicit PrefabBodyNodeGuids(Allocator& allocator) noexcept : index(allocator) {
    }

    HashMap<ObjectHandle, uint32> index;
    // 원본 노드 정보다(본문 노드 순서 — 이 객체보다 오래 살아야 한다).
    Span<const PrefabNodeInfo> info;
    // 사본 id다(LookupCopy만 쓴다).
    AssetId copy{};

    // nodes(Stage 노드 순서)의 색인을 만든다. 오류: 할당 실패.
    Result<void> Build(Span<const ObjectHandle> nodes) noexcept {
        if (!index.Reserve(nodes.Size())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (usize node = 0; node < nodes.Size(); ++node) {
            if (auto inserted = index.Insert(nodes[node], static_cast<uint32>(node)); !inserted) {
                return Result<void>::Failure(inserted.Error());
            }
        }

        return Result<void>::Success();
    }

    // node의 원본 NodeGuid다. 오류: 색인에 없는 노드·nodeInfo 범위 밖 NotFound.
    static Result<Guid> Lookup(ObjectHandle node, void* user) noexcept {
        const auto* self = static_cast<const PrefabBodyNodeGuids*>(user);
        const uint32* found = self->index.Find(node);
        if (found == nullptr || *found >= self->info.Size()) {
            return Result<Guid>::Failure(ErrorCode::NotFound);
        }

        return Result<Guid>::Success(self->info[*found].node);
    }

    // node의 사본 NodeGuid다(PrefabDuplicatedNodeGuid(copy, 원본 값)). 오류: Lookup과 같다.
    static Result<Guid> LookupCopy(ObjectHandle node, void* user) noexcept {
        auto old = Lookup(node, user);
        if (!old) {
            return old;
        }

        return Result<Guid>::Success(PrefabDuplicatedNodeGuid(
            static_cast<const PrefabBodyNodeGuids*>(user)->copy, old.Value()));
    }
};

// 다시 인코딩한 본문 타입 테이블·subobject 테이블이 저장한 값과 같은지다(16.34.2절 D6 — 복제는 노드
// 이름만, 제자리 재발급은 문구 id만 바뀌므로 테이블은 같아야 한다).
bool SamePrefabBodyTables(const WorldBodyDescription& description, Span<const WorldBodyType> types,
                          Span<const WorldBodySubobject> subobjects) noexcept;

// PrefabAsset 제자리 문구 재발급 hook이다(AssetTextReissueHook — Docs/Design/Localization 7.3절
// "LZ5c3e2b1 구현 규칙" e2b1b2). 본문을 임시 Registry에 올려 저장한 contentRevision과
// 대조하고(어긋나면 Unsupported와 "다시 저장" Error 로그), 본문을 자기 id와 고른 id로 다시
// 인코딩한다(WorldBodyRewrite textIds). 자기 override 집합과 중첩 배치 집합 payload의 같은 id도
// 바꾸고(RewritePrefabOverrideTextIds) contentRevision을 다시 센다. 바뀐 본문은 sink.ReplaceBulk로,
// 칸(contentRevision·overrides·nested)은 sink.ReplaceFields로 준다. NodeGuid·Entity·Soft 값·행은
// 그대로다. 고른 id가 어디에도 없으면 아무것도 주지 않는다.
//
// 사용 예(등록):
//   hooks.reissueTexts = &prefab_editor_detail::ReissuePrefabTexts;
//
// 인자: chosen은 비지 않은 엄격 오름차순·null 없는 목록(IsChosenTextIdList)이고 호출 동안만 쓴다.
// 오류: 빈·꼴이 아닌 chosen·context.asset이 대표 id와 다름(Error 로그)·본문 없는 prefab인데 Name
// pool 없음(Error 로그) InvalidArgument, 본문 읽기·해석·인코딩 오류(Error 로그), 저장한
// contentRevision이 지금 값과 다름(낡음 — 고른 id가 없어도 먼저) Unsupported(Error 로그), sink
// 오류, 할당 실패.
Result<void> ReissuePrefabTexts(const AssetTypeHookContext& context, Span<const Guid> chosen,
                                AssetDuplicateSink& sink) noexcept;

} // namespace rocks::prefab_editor_detail
