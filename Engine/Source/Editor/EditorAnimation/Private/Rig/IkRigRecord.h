#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <Object/NativeClass.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

class EditorPackageSet;
class IkRig;
class IkSolverLinkEditor;

} // namespace rocks

namespace rocks::editor {

class EditCommands;
class EditDocument;

// rig를 고치는 데 쓰는 것이다. 모두 IkRigRecord보다 오래 산다.
struct IkRigRecordArgs {
    EditDocument* document = nullptr;
    EditCommands* commands = nullptr;
    EditorPackageSet* packages = nullptr;
    ObjectHandle rig{};
};

// rig 에셋과 그 솔버 여럿을 고치는 일 하나를 실행 취소 한 단계로 묶는다(Docs/Design/IkRig 6.6절).
// 하나라도 실패하면 Finish가 모두 되돌린다. 바뀐 것이 없으면 단계가 남지 않는다. 소유 스레드
// 전용이다.
//
// 사용 예:
//   IkRigRecord record(args);
//   Result<void> done = record.Begin("Rename Goal");
//   if (done) {
//       done = record.EditRig({"goals", "chains"}, [&](IkRig& rig) noexcept {
//           return Result<bool>::Success(RenameIkRigGoal(rig, goal, name));
//       });
//   }
//   return record.Finish(Move(done));
class IkRigRecord final {
public:
    explicit IkRigRecord(const IkRigRecordArgs& args) noexcept;
    // 닫지 않은 기록은 되돌린다.
    ~IkRigRecord() noexcept;

    IkRigRecord(const IkRigRecord&) = delete;
    IkRigRecord& operator=(const IkRigRecord&) = delete;

    // 오류: 고칠 수 없는 문서 PermissionDenied, 다른 편집이 열려 있음 Busy.
    Result<void> Begin(StringView title) noexcept;
    // done이 성공이면 기록을 닫고, 아니면 Begin 뒤의 일을 모두 되돌리고 그 오류를 준다.
    Result<void> Finish(Result<void> done) noexcept;

    // rig의 최상위 필드 fields만 고치는 edit를 부른다. edit는 Result<bool>(IkRig&)이고 바뀌었으면
    // 참이다. 거짓이면 기록하지 않는다.
    template <class Edit>
    Result<void> EditRig(Span<const StringView> fields, Edit&& edit) noexcept {
        return WriteRig(fields,
                        RigWrite::CreateLambda([&edit](IkRig& rig) noexcept { return edit(rig); }));
    }

    // solver가 알린 칸을 고치는 edit를 부른다. edit는 Result<bool>(IkSolverLinkEditor&)이다. 칸을
    // 알리지 않은 솔버면 부르지 않는다.
    template <class Edit>
    Result<void> EditSolver(ObjectHandle solver, Edit&& edit) noexcept {
        return WriteSolver(solver,
                           SolverWrite::CreateLambda([&edit](IkSolverLinkEditor& editor) noexcept {
                               return edit(editor);
                           }));
    }

    // object의 최상위 필드 field를 고치는 edit를 부른다. edit는 Result<bool>(T&)이다. 오류: T가
    // 아님 TypeMismatch.
    template <class T, class Edit>
    Result<void> EditObject(ObjectHandle object, StringView field, Edit&& edit) noexcept {
        const StringView fields[] = {field};
        return Write(object, fields,
                     ObjectWrite::CreateLambda([&](ObjectHandle target, uint32) noexcept {
                         auto borrowed = Registry().ResolveForWrite<T>(Access(), target);
                         auto value = borrowed ? borrowed.Value().Get()
                                               : Result<T*>::Failure(borrowed.Error());
                         return value ? edit(*value.Value()) : Result<bool>::Failure(value.Error());
                     }));
    }

    // type의 솔버를 목록 끝에 더한다.
    Result<ObjectHandle> AddSolver(TypeId type) noexcept;
    // 목록의 번호 indices를 빼고, 더는 목록에 없는 객체를 지운다. 기록의 마지막 일이어야 한다.
    // 그래야 실행 취소가 객체를 먼저 되살린다.
    Result<void> RemoveSolvers(Span<const uint32> indices) noexcept;

    ObjectRegistry& Registry() const noexcept;
    ObjectAccessContext Access() const noexcept;

private:
    using RigWrite = Delegate<Result<bool>(IkRig&)>;
    using SolverWrite = Delegate<Result<bool>(IkSolverLinkEditor&)>;
    using ObjectWrite = Delegate<Result<bool>(ObjectHandle, uint32)>;

    Result<void> WriteRig(Span<const StringView> fields, const RigWrite& write) noexcept;
    Result<void> WriteSolver(ObjectHandle solver, const SolverWrite& write) noexcept;
    Result<void> Write(ObjectHandle object, Span<const StringView> fields,
                       const ObjectWrite& write) noexcept;
    // 점 앞의 이름만 본다. 예: "settings.goals"는 settings다.
    Result<Guid> FieldOf(ObjectHandle object, StringView path) const noexcept;

    IkRigRecordArgs args_;
    uint64 transaction_ = 0;
    StringView title_{};
};

} // namespace rocks::editor
