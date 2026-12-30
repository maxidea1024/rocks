#pragma once

#include "PrefabRowShape.h"
#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Object/ConstructionContext.h>
#include <Prefab/PrefabAsset.h>

// 본문 → 중첩 참조 행(PrefabCrossReference)을 객체 자리에 쓰는 공용 부품이다(Docs/Design/Prefab
// 15.24절·15.29.10절). 펼치기(PrefabExpand.cpp — 임시 Registry의 펼친 노드)와 편집 열기
// (PrefabSpawn.cpp PlacePrefabArchetype — 편집 World의 놓인 본문과 이미 spawn한 중첩 인스턴스)가
// 함께 쓴다. 대상 찾기(행 대상 주소 → handle)는 쓰는 쪽 몫이다.
//
// 사용 예(Stage 뒤·Commit 전 — 대상은 Alive 객체나 같은 transaction의 staged 객체):
//   prefab_row_write::RowWriter writer(allocator, cooked, asset, failure, &OnIssue, user);
//   if (auto prepared = writer.Prepare(rows); !prepared) { return prepared; }
//   for (usize row = 0; row < rows.Size(); ++row) {
//       if (auto classified = writer.Classify(transaction, registry, access, row,
//                                             referrerOf(row), targetOf(row));
//           !classified) { return classified; }
//   }
//   if (auto written = writer.WriteStrong(registry, access, transaction); !written) { ... }
//   ... transaction.Commit ...
//   if (auto restored = writer.RestoreWeak(registry, access); !restored) { ... }
namespace rocks::prefab_row_write {

// 행 진단 하나를 받는다(row는 행 번호, 행마다 진단은 많아야 하나). 오류는 쓰기 실패로 그대로
// 나간다(할당 실패 등).
using RowIssueSink = Result<void> (*)(void* user, AssetDiagnosticCode code, usize row) noexcept;

// 행 경로를 경로 단계로 옮긴다(입력 계약이 단계 수 1..MaxPropertyPathSteps를 보장한다).
PropertyPath RowPath(const PrefabCrossReference& row,
                     PathStep (&steps)[MaxPropertyPathSteps]) noexcept;

// 행 쓰기 하나의 상태다(행마다 자리 종류·referrer·대상 handle). 같은 객체를 여러 번 Prepare로
// 다시 쓴다. 만든 쪽 스레드 전용이다.
class RowWriter {
public:
    // cooked면 고아·타입 진단을 실패로 바꾸고 EditorOnly 단계 행을 진단 없이 건너뛴다(15.25절).
    // asset은 로그·진단의 prefab, failure(null 가능)는 실패 진단을 받는다.
    RowWriter(Allocator& allocator, bool cooked, AssetId asset, AssetDiagnostic* failure,
              RowIssueSink issue, void* issueUser) noexcept;

    // rows로 상태를 다시 잡는다(모든 행 Skip). rows는 RestoreWeak까지 살아 있어야 한다.
    // 오류: 할당 실패 OutOfMemory.
    Result<void> Prepare(Span<const PrefabCrossReference> rows) noexcept;

    // 행 row의 자리를 referrer에서 풀어 가른다. target이 null이면 지운 대상
    // (PrefabReferenceToRemovedNode 진단)이고 행을 건너뛴다. referrer는 transaction의 staged
    // 객체다. 오류: 풀기 실패(진단으로 바꾸지 못한 것), Cooked 고아·타입 진단 InvalidArgument.
    Result<void> Classify(ConstructionContext& transaction, ObjectRegistry& registry,
                          const ObjectAccessContext& access, usize row, ObjectHandle referrer,
                          ObjectHandle target) noexcept;

    // 강한 자리(단일·ObjectRefArray 원소)를 staged로 쓴다(같은 컨테이너의 이웃 원소 행은 준비 사본
    // 하나로 모은다). 오류: 쓰기 실패(타입 진단으로 바꾸지 못한 것 — 원소 index 범위 밖
    // CorruptData), 사본 게시 실패.
    Result<void> WriteStrong(ObjectRegistry& registry, const ObjectAccessContext& access,
                             ConstructionContext& transaction) noexcept;

    // weak 자리를 쓴다(Commit 뒤 — referrer와 대상이 게시된 객체). 오류는 WriteStrong과 같다.
    Result<void> RestoreWeak(ObjectRegistry& registry, const ObjectAccessContext& access) noexcept;

private:
    Result<void> Fail(ErrorCode error,
                      AssetDiagnosticCode code = AssetDiagnosticCode::None) const noexcept;
    Result<void> Issue(AssetDiagnosticCode code, usize row) noexcept;
    Result<void> RowFailed(usize row, ErrorCode error, PropertyPathError reason) noexcept;
    Result<void> WriteElements(ObjectRegistry& registry, const ObjectAccessContext& access,
                               ConstructionContext& transaction, usize first, usize end) noexcept;

    Allocator& allocator_;
    bool cooked_ = false;
    AssetId asset_{};
    AssetDiagnostic* failure_ = nullptr;
    RowIssueSink issue_ = nullptr;
    void* issueUser_ = nullptr;
    Span<const PrefabCrossReference> rows_{};
    Array<ExpandRowSlot> slots_;
    Array<ObjectHandle> referrers_;
    Array<ObjectHandle> targets_;
};

} // namespace rocks::prefab_row_write
