#pragma once

#include <Base/Types.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

// 추적 패키지 하나의 dirty 상태다(Docs/Design/RocksStrata/19-EditDocuments.ko.md 19.3절).
struct PackageDirtyState {
    bool dirty = false;
    // 파일이 아직 없는 새 패키지다(늘 dirty — 디스크와 같아질 수 없다). 되돌린 재임포트의 출력
    // (EditorPackageInfo::withdrawn)은 거짓이고 dirty는 그 뒤 고쳤는지다.
    bool unsaved = false;
    // 저장 수(dirty fence)다: 자동 저장이 아닌 저장이 성공할 때마다 오른다. 기록 뒤 이 값이
    // 바뀌었으면 그 기록으로 undo한 상태는 디스크와 다르다(UE
    // FTransactionPackageDirtyFenceCounter).
    uint64 saves = 0;
    // 고칠 수 없는 패키지다(읽기 전용으로 열렸거나 저장이 막혔다). 기록부는 보지 않는다. 바꿀
    // 객체를 미리 알 수 없는 편집(에디터 버튼)이 이것으로 쓰기를 막는다.
    bool readOnly = false;
};

// 기록부가 패키지 dirty를 읽고 두는 통로다(19.3절 — dirty는 기록부만 켠다, UE UObject::Modify가
// 기록과 MarkPackageDirty를 함께 하는 것과 같다). Registry 하나의 기록부에 하나를 건다
// (TransactionHistory::SetPackageTracker). 구현은 에셋 편집 기반(EditorPackageSet)과 World
// 문서(레벨 패키지)다. 소유 스레드에서 불린다. 콜백 안의 기록부 연산(Begin·End·Cancel·Undo·
// Redo·Reset·구조 진입)은 Busy다(적용·기록 중이다).
//
// 수명: 기록부에 건 동안 살아야 한다. 기록부를 소유한 쪽이 추적기이면 소멸자 첫 줄에서
// SetPackageTracker(nullptr)를 부른다.
//
// 사용 예(시험 — 객체마다 패키지를 정해 둔다):
//   class Tracker final : public PackageDirtyTracker { ... };
//   Tracker tracker;
//   history.SetPackageTracker(&tracker);
class PackageDirtyTracker {
public:
    // object가 속한 추적 패키지를 package에 두고 참이다. 추적하지 않는 객체(Transient·패키지 밖)는
    // 거짓이다. 기록부는 구조 단계에서 Level·Actor 같은 기준 객체(StructuralStep::
    // VisitPackageAnchors)도 넘긴다.
    virtual bool PackageOf(ObjectHandle object, AssetId& package) const noexcept = 0;
    // 열린 패키지의 상태를 state에 두고 참이다. 닫혔으면 거짓이다.
    virtual bool State(AssetId package, PackageDirtyState& state) const noexcept = 0;
    // dirty를 둔다(세대를 올린다). unsaved 패키지는 거짓을 무시한다. 닫힌 패키지는 무시한다.
    virtual void SetDirty(AssetId package, bool dirty) noexcept = 0;

protected:
    ~PackageDirtyTracker() = default;
};

} // namespace rocks::editor
