#pragma once

#include "PrefabMarkRecorder.h"
#include "PrefabMarkStore.h"
#include "PlacedPrefabRebase.h"
#include "PlacedPrefabRules.h"
#include "PlacedPrefabValues.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <EditorBackend/WorldEditing/PlacedPrefabIssue.h>
#include <PrefabEditor/PrefabPlacementSync.h>

namespace rocks {

class PrefabSubsystem;

} // namespace rocks

namespace rocks::editor {

class WorldDocument;

// 편집 중인 레벨에 놓은 prefab 인스턴스를 저장과 잇는 서비스다(Docs/Design/Prefab/
// 38-Pf10Stages.ko.md 16.45.17절 "서비스의 수명"). 있는 동안 레벨을 저장하거나 Tryout으로 복제하면
// 인스턴스의 지금 상태에서 배치를 다시 만든다. 인스턴스마다 명시 override 표지를 쥐어, 원형과 같은
// 값으로 고정한 override도 저장에 남긴다. 편집 명령이 고친 값에는 표지를 더하고 함께 기록한다.
//
// 수명: EditorLevelSession이 쥔다. 문서가 시작한 뒤에 만들고 World 서비스보다 먼저 있다. 기록부의
// 단계가 가리키므로 문서보다 나중에, World보다 먼저 없앤다.
//
// 편집 World의 소유 스레드 전용이다.
class PrefabEditService final : public detail::PlacedPrefabValues {
public:
    // document에 물려받은 문구의 질의와 표지 기록을 걸고 subsystem의 배치에 동기화를 건다.
    // subsystem은 공급이 붙어 있어야 한다. 오류: 공급이 없음 NotReady, 동기화가 이미 걸려 있음
    // AlreadyExists, 할당 실패. 실패하면 아무것도 걸려 있지 않다.
    // packages는 저장하지 않은 prefab을 가리는 데 쓰고 서비스보다 오래 산다.
    static Result<UniquePtr<PrefabEditService>> Create(Allocator& allocator,
                                                       PrefabSubsystem& subsystem,
                                                       WorldDocument& document,
                                                       const EditorPackageSet& packages) noexcept;

    // UniquePtr::TryMake가 쓴다(Create로 만든다).
    PrefabEditService(Allocator& allocator, PrefabWorld& prefabs,
                      TransactionHistory& history) noexcept;
    PrefabEditService(const PrefabEditService&) = delete;
    PrefabEditService& operator=(const PrefabEditService&) = delete;

    // 인스턴스 record의 명시 표지다(PrefabMarkStore::Acquire).
    Result<PrefabExplicitOverrides*> Marks(const PrefabInstanceRecord& record) noexcept {
        return marks_.Acquire(record);
    }

    PrefabPlacementSync& Sync() noexcept {
        return *sync_;
    }

    // prefab을 저장한 뒤 인스턴스를 맞추는 쪽이다.
    detail::PlacedPrefabRebase& Rebase() noexcept {
        return *rebase_;
    }

    const detail::PlacedPrefabRebase& Rebase() const noexcept {
        return *rebase_;
    }

    // 마지막으로 배치를 기록할 때(저장이나 Tryout의 복제) 만난 것이다.
    Span<const PlacedPrefabIssue> Issues() const noexcept {
        return issues_.View();
    }

    bool CanEdit(ObjectHandle object) const noexcept override;
    CommandIssue FieldIssue(ObjectHandle object, const EditQuery& query) const noexcept override;
    CommandIssue ValueIssue(ObjectHandle object, const FieldValue& value) const noexcept override;
    bool ChecksResult(ObjectHandle object, Span<const EditItem> items) const noexcept override;
    bool AcceptsResult(ObjectHandle object, Span<const EditItem> items) const noexcept override;
    Result<bool> FindDifferences(ObjectHandle object, Span<const PropertyPath> paths,
                                 Span<bool> differs) noexcept override;
    bool HasPrefabDefaults(ObjectHandle object) const noexcept override;
    Result<EditOutcome> Revert(Span<const ObjectHandle> objects, PropertyPath path,
                               EditOrigin origin) noexcept override;

private:
    static Result<void> FillInput(PrefabInstanceId instance, const PrefabInstanceRecord& record,
                                  PrefabPlacementCaptureInput& input, void* user) noexcept;

    static void NoteIssues(Span<const PrefabPlacementIssue> issues, void* user) noexcept;

    // record의 인스턴스에서 밖의 객체를 가리키는 객체를 issues_에 더한다. 하나도 없으면 거짓이다.
    bool NoteOutsideHolders(const PrefabInstanceRecord& record, AssetDiagnosticCode code) noexcept;

    // object가 원형 노드인 인스턴스다. 아니면 null이다.
    const PrefabInstanceRecord* FindNodeInstance(ObjectHandle object) const noexcept;

    Allocator& allocator_;
    PrefabWorld& prefabs_;
    detail::PlacedPrefabRules rules_;
    detail::PrefabMarkStore marks_;
    detail::PrefabMarkRecorder recorder_;
    Array<PlacedPrefabIssue> issues_;
    // 표지를 읽으므로 먼저 부순다.
    UniquePtr<PrefabPlacementSync> sync_;
    // 동기화를 쓰므로 먼저 부순다.
    UniquePtr<detail::PlacedPrefabRebase> rebase_;
};

} // namespace rocks::editor
