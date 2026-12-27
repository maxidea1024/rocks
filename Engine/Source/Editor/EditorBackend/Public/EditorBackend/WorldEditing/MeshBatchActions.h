#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <EditorBackend/WorldEditing/ComponentActions.h>
#include <LevelMeshBatching/MeshBatchReport.h>
#include <World/World.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

// 원본 레벨을 읽는 데 쓰는 값이다. 포인터는 호출 동안 살아 있어야 한다.
struct MeshBatchRebuildInput {
    // 편집 레벨을 연 패키지 집합이다.
    EditorPackageSet* packages = nullptr;
    // 그 집합이 쓰는 이름 표다.
    NamePool* names = nullptr;
    // 설정 문맥이다(null이어도 된다).
    config::ConfigContext* settings = nullptr;
    // 원본을 잠깐 여는 World의 실행 문맥이다. 편집 World와 달라야 한다.
    ContextId context;
    // 내용이 같아도 다시 만든다. 구운 컴포넌트를 손으로 고친 뒤 되돌리는 길이다.
    bool force = false;
};

// 레벨에 놓인 묶음 Actor(LevelMeshBatchActor)의 편집 동작이다(Docs/Design/Prefab/
// 35-Pf9cMeshBatch.ko.md 16.43.9절 — UE APackedLevelActor::UpdateLevelInstanceFromWorldAsset).
// 화면이 없고, Strata의 메뉴가 부른다. 게임 스레드 전용이다.
//
// 사용 예:
//   MeshBatchReport report(allocator);
//   AssetDiagnostic failure;
//   MeshBatchRebuildInput input{&packages, &names, settings, batchingContext, true};
//   const CommandResult rebuilt = MeshBatchActions::Rebuild(target, document->Revision(), actor,
//                                                           input, report, &failure);
//   if (rebuilt.IsSuccess() && !report.isUpToDate) { ShowSkipped(report.skipped.View()); }
class ROCKS_EDITORBACKEND_API MeshBatchActions final {
public:
    static constexpr StringView RebuildTitle = "Rebuild Mesh Batch";

    // actor의 구운 컴포넌트를 지우고 원본(sourceLevel)에서 다시 만든다. 되돌리기 하나다. Actor와
    // root의 값, 사람이 붙인 컴포넌트는 그대로다. 내용이 같으면(batchKey) 바꾸지 않고 기록도 없이
    // 성공이며 out.isUpToDate가 참이다(input.force가 아닐 때). 원본은 Transaction을 열기 전에
    // 읽으므로 읽기에 실패하면 아무것도 바뀌지 않는다. target.selects는 보지 않는다(지운
    // 컴포넌트만 선택에서 빠진다).
    //
    // 거부(Warning 로그): 묶음 Actor가 아니거나, prefab 인스턴스에 속하거나(prefab을 다시 묶는다),
    // root가 Static이 아님 InvalidTarget. revision이 다르면 Conflict다. 실패: ReadLevelMeshBatch의
    // 오류, 구조 편집과 값 쓰기의 오류(모두 취소한다). failure는 에셋 계층이 낸 오류일 때만
    // 채운다(null이어도 된다).
    static CommandResult Rebuild(const ComponentEditTarget& target, uint64 revision,
                                 ObjectHandle actor, const MeshBatchRebuildInput& input,
                                 MeshBatchReport& out, AssetDiagnostic* failure) noexcept;
};

} // namespace rocks::editor
