#include <ReflectionTestFixtures/AssignFixture.generated.h>
#include <ReflectionTestFixtures/EditorMetaFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <DynamicMesh/DynamicMesh.h>
#include <DynamicMesh/MeshPrimitives.h>
#include <EditorBackend/RegistryEditing.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Input/InputEvent.h>
#include <MeshModelingTools/MeshTool.h>
#include <MeshModelingTools/MeshToolChange.h>
#include <MeshModelingTools/MeshToolHost.h>
#include <MeshModelingTools/MeshToolListener.h>
#include <MeshModelingTools/MeshToolRegistry.h>
#include <MeshModelingTools/MeshToolSession.h>
#include <Object/EditObjects.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <UiCore/KeyEvent.h>

// 메시 도구 세션의 시험이다(Docs/Design/MeshModeling 2.7절). 창 없이 가짜 도구와 가짜 창으로 돈다.
// 편집 중인 메시에 넘긴 횟수는 holder.count의 편집으로 기록부에 남긴다.
namespace mesh_tool_session_tests_file {

using namespace rocks;
using namespace rocks::editor;
using reflection_fixture::AssignHolder;
using reflection_fixture::EditorMetaOutOfRange;

namespace {

template <class T>
ErrorCode ErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

// 도구가 시험과 나누는 값이다. 도구가 부서진 뒤에도 산다.
struct ToolProbe {
    bool hasAccept = true;
    bool canAccept = true;
    ErrorCode startError = ErrorCode::None;
    ErrorCode finishError = ErrorCode::None;
    // Accept에서 메시를 넘기는가다.
    bool commits = true;
    // Finish가 Commit한 뒤 실패하는가다.
    bool failsAfterCommit = false;
    // OnPress 안에서 끝내거나 다른 도구를 켠다.
    bool endsOnPress = false;
    StringView startsOnPress{};
    // OnPress 안에서 지금 본이 바뀐다.
    bool picksOnPress = false;
    bool takesKeys = false;
    // 누름마다 제스처를 열고, 끝나면 5를 더한 것을 기록한다. 기록하기 전에는 수락할 수 없다.
    bool gestures = false;
    // 세션이 닫는 제스처에 3을 더한 것을 기록한다.
    bool keepsLostGesture = false;

    MeshToolSession* session = nullptr;
    MeshToolContext* context = nullptr;
    int32 value = 0;
    uint32 alive = 0;
    uint32 starts = 0;
    uint32 finishes = 0;
    MeshToolEnd lastEnd = MeshToolEnd::Complete;
    uint32 settingsChanges = 0;
    uint32 boneChanges = 0;
    uint32 presses = 0;
    uint32 drags = 0;
    uint32 lostPresses = 0;
    uint32 lostGestures = 0;
    ErrorCode recordInStart = ErrorCode::None;
    ErrorCode commitInStart = ErrorCode::None;
};

// probe.value를 더하고 빼는 변경이다.
class AddChange final : public MeshToolChange {
public:
    AddChange(ToolProbe& probe, int32 amount) noexcept : probe_(probe), amount_(amount) {
    }

    Result<void> Apply() noexcept override {
        probe_.value += amount_;
        return Result<void>::Success();
    }
    Result<void> Revert() noexcept override {
        probe_.value -= amount_;
        return Result<void>::Success();
    }
    usize ByteSize() const noexcept override {
        return 1000;
    }

private:
    ToolProbe& probe_;
    int32 amount_;
};

Result<void> AddRecorded(ToolProbe& probe, MeshToolContext& context, int32 amount) noexcept {
    auto made = UniquePtr<AddChange>::TryMake(context.GetAllocator(), probe, amount);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    probe.value += amount;
    UniquePtr<MeshToolChange> change = Move(made.Value());
    auto recorded = context.Record(change, "Add");
    if (!recorded) {
        probe.value -= amount;
    }

    return recorded;
}

class FakeTool final : public MeshTool {
public:
    explicit FakeTool(ToolProbe& probe) noexcept : probe_(probe) {
        ++probe_.alive;
    }
    ~FakeTool() noexcept override {
        --probe_.alive;
        probe_.context = nullptr;
    }

    Result<void> Start(MeshToolContext& context) noexcept override {
        ++probe_.starts;
        probe_.recordInStart = ErrorOf(AddRecorded(probe_, context, 1));
        DynamicMesh mesh(context.GetAllocator());
        probe_.commitInStart = ErrorOf(context.Commit(Move(mesh), "Early"));
        if (probe_.startError != ErrorCode::None) {
            return Result<void>::Failure(probe_.startError);
        }

        probe_.context = &context;
        probe_.value = 0;
        return Result<void>::Success();
    }

    Result<void> Finish(MeshToolEnd end) noexcept override {
        ++probe_.finishes;
        probe_.lastEnd = end;
        if (end == MeshToolEnd::Accept && probe_.commits) {
            DynamicMesh mesh(probe_.context->GetAllocator());
            if (auto copied = mesh.CopyFrom(probe_.context->Mesh()); !copied) {
                return copied;
            }

            if (auto committed = probe_.context->Commit(Move(mesh), "Fake Edit"); !committed) {
                return committed;
            }
        }

        if (probe_.failsAfterCommit) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        return probe_.finishError == ErrorCode::None ? Result<void>::Success()
                                                     : Result<void>::Failure(probe_.finishError);
    }

    bool HasAccept() const noexcept override {
        return probe_.hasAccept;
    }
    bool CanAccept() const noexcept override {
        return probe_.canAccept;
    }
    void OnSettingsChanged() noexcept override {
        ++probe_.settingsChanges;
    }
    void OnCurrentBoneChanged() noexcept override {
        ++probe_.boneChanges;
    }
    bool OnKeyEvent(const ui::KeyEvent&) noexcept override {
        return probe_.takesKeys;
    }

    bool OnPress(const EditorViewportPointer&) noexcept override {
        ++probe_.presses;
        if (probe_.gestures) {
            return probe_.context->BeginGesture("Stroke").IsOk();
        }

        if (probe_.endsOnPress) {
            (void)probe_.session->End(MeshToolEnd::Cancel);
            // 자기 함수 안에서는 부서지지 않는다.
            return probe_.alive == 1;
        }

        if (probe_.picksOnPress) {
            probe_.session->NoteCurrentBone();
            // 자기 함수 안에서는 불리지 않는다.
            return probe_.boneChanges == 0;
        }

        if (!probe_.startsOnPress.IsEmpty()) {
            (void)probe_.session->Start(probe_.startsOnPress);
        }

        return true;
    }
    void OnDrag(const EditorViewportPointer&) noexcept override {
        ++probe_.drags;
    }
    void OnPressLost() noexcept override {
        ++probe_.lostPresses;
        if (probe_.gestures) {
            EndStroke();
        }
    }
    void OnRelease(const EditorViewportPointer&) noexcept override {
        if (probe_.gestures) {
            EndStroke();
        }
    }
    void OnGestureLost() noexcept override {
        ++probe_.lostGestures;
        if (probe_.keepsLostGesture) {
            (void)AddRecorded(probe_, *probe_.context, 3);
        }
    }

private:
    void EndStroke() noexcept {
        (void)AddRecorded(probe_, *probe_.context, 5);
        probe_.canAccept = true;
        probe_.context->EndGesture();
    }

    ToolProbe& probe_;
};

class Recorder final : public MeshToolListener {
public:
    void OnToolStarted(MeshToolSession&) noexcept override {
        ++started;
    }
    void OnToolEnded(MeshToolSession& session, StringView id, MeshToolEnd end) noexcept override {
        ++ended;
        lastEnd = end;
        idWasKnown = !id.IsEmpty();
        wasActive = session.IsActive();
        if (leaves) {
            session.RemoveListener(*this);
        }
    }
    void OnToolSettingsChanged(MeshToolSession&) noexcept override {
        ++settings;
    }
    void OnToolListChanged(MeshToolSession&) noexcept override {
        ++lists;
    }

    uint32 started = 0;
    uint32 ended = 0;
    uint32 settings = 0;
    uint32 lists = 0;
    MeshToolEnd lastEnd = MeshToolEnd::Complete;
    bool idWasKnown = false;
    bool wasActive = false;
    bool leaves = false;
};

struct Fixture final : MeshToolHost {
    explicit Fixture(TransactionLimits limits = {}) noexcept
        : types(allocator), registration(types, allocator),
          registry(allocator, types, {0x4D4D5345, 1}), mesh(allocator),
          editing(allocator, registry, registry.OwnerAccess(), limits), tools(allocator),
          session(allocator, tools, *this) {
    }

    bool Start() noexcept {
        if (!generated::ReflectionTestFixtures::RegisterModuleTypes(registration)) {
            return false;
        }

        auto made = registry.NewObject<AssignHolder>(registry.OwnerAccess(),
                                                     TypeIdOf<AssignHolder>(), {}, {});
        if (!made) {
            return false;
        }

        holder = Move(made.Value());
        auto lease = types.Acquire(TypeIdOf<AssignHolder>());
        return lease && ParsePropertyPath(lease.Value(), "count", countPath) && editing.Start() &&
               BuildCubeMesh(mesh, 10.0) && session.Open() && session.AddListener(recorder) &&
               Register("A", first, firstToken) && Register("B", second, secondToken);
    }

    bool Register(StringView id, ToolProbe& probe, MeshToolToken& token) noexcept {
        probe.session = &session;
        ToolProbe* target = &probe;
        MeshToolDesc desc;
        desc.id = id;
        desc.displayName = Text::FromValue(id);
        desc.group = "Test";
        desc.settings = settingsType;
        desc.make = Delegate<Result<UniquePtr<MeshTool>>(Allocator&)>::CreateLambda(
            [target](Allocator& allocator_) noexcept -> Result<UniquePtr<MeshTool>> {
                auto tool = UniquePtr<FakeTool>::TryMake(allocator_, *target);
                if (!tool) {
                    return Result<UniquePtr<MeshTool>>::Failure(tool.Error());
                }

                UniquePtr<MeshTool> owned = Move(tool.Value());
                return Result<UniquePtr<MeshTool>>::Success(Move(owned));
            });
        auto added = tools.Register(Move(desc));
        if (!added) {
            return false;
        }

        token = Move(added.Value());
        return true;
    }

    int32 CountOf(ObjectHandle object) noexcept {
        auto borrowed = registry.Resolve<AssignHolder>(registry.OwnerAccess(), object);
        if (!borrowed) {
            return -1;
        }

        auto resolved = borrowed.Value().Get();
        return resolved ? resolved.Value()->count : -1;
    }

    float ScaleOf(ObjectHandle object) noexcept {
        auto borrowed = registry.Resolve<EditorMetaOutOfRange>(registry.OwnerAccess(), object);
        if (!borrowed) {
            return -1.0f;
        }

        auto resolved = borrowed.Value().Get();
        return resolved ? resolved.Value()->scale : -1.0f;
    }

    // 편집 중인 메시에 넘긴 횟수 + 에셋에 적용한 횟수 * 100이다(되돌리면 준다).
    int32 Committed() noexcept {
        return CountOf(holder.Handle());
    }

    Result<void> SetCount(ObjectHandle object, int32 value) noexcept {
        FieldValue field(allocator);
        field.kind = ValueKind::Int32;
        field.signedInteger = value;
        const ObjectHandle objects[] = {object};
        auto done = EditField(registry, registry.OwnerAccess(), objects, countPath.View(), field,
                              EditChangeKind::Committed, EditOrigin::User);
        return done ? Result<void>::Success() : Result<void>::Failure(done.Error());
    }

    Result<void> Add(ToolProbe& probe, int32 amount) noexcept {
        return AddRecorded(probe, *probe.context, amount);
    }

    TransactionHistory& History() noexcept override {
        return editing.History();
    }
    const DynamicMesh& Mesh() const noexcept override {
        return mesh;
    }
    Result<void> Commit(DynamicMesh&& edited) noexcept override {
        if (commitError != ErrorCode::None) {
            return Result<void>::Failure(commitError);
        }

        if (auto counted = SetCount(holder.Handle(), Committed() + 1); !counted) {
            return counted;
        }

        mesh = Move(edited);
        return Result<void>::Success();
    }
    Result<void> ApplyToAsset() noexcept override {
        if (applyError != ErrorCode::None) {
            return Result<void>::Failure(applyError);
        }

        return SetCount(holder.Handle(), Committed() + 100);
    }
    void ShowPreview(const DynamicMesh* shown) noexcept override {
        previewClears += shown == nullptr ? 1 : 0;
    }
    Result<void> ShowVertexColors(Span<const LinearColor> colors) noexcept override {
        colorClears += colors.IsEmpty() ? 1 : 0;
        return Result<void>::Success();
    }
    void SettleEdits(bool keeps) noexcept override {
        ++settles;
        lastSettleKeeps = keeps;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    ObjectRegistry registry;
    DynamicMesh mesh;
    RootRef<AssignHolder> holder;
    PropertyPathBuffer countPath;
    // Start 전에 바꾼다.
    TypeId settingsType = TypeIdOf<AssignHolder>();
    RegistryEditing editing;
    Recorder recorder;
    ToolProbe first;
    ToolProbe second;
    ErrorCode commitError = ErrorCode::None;
    ErrorCode applyError = ErrorCode::None;
    uint32 settles = 0;
    uint32 previewClears = 0;
    uint32 colorClears = 0;
    bool lastSettleKeeps = false;
    MeshToolRegistry tools;
    MeshToolToken firstToken;
    MeshToolToken secondToken;
    MeshToolSession session;
};

EditorViewportPointer Pointer() noexcept {
    return {};
}

bool SendKey(MeshToolSession& session, input::Key key, bool repeat = false) noexcept {
    input::InputEvent event;
    event.type = input::InputEventType::KeyDown;
    event.key = key;
    event.repeat = repeat;
    const ui::KeyEvent sent{.input = event};
    return session.OnKeyEvent(sent);
}

TEST(MeshToolRegistry_ChecksAndOrders) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    MeshToolToken token;
    CHECK(!fixture.Register("", fixture.first, token));
    CHECK(!fixture.Register("A", fixture.first, token));
    CHECK(ErrorOf(fixture.tools.Register(MeshToolDesc{})) == ErrorCode::InvalidArgument);
    REQUIRE(fixture.tools.Count() == 2);
    CHECK(fixture.tools.At(0).id == "A");
    CHECK(fixture.tools.At(1).id == "B");

    const uint32 lists = fixture.recorder.lists;
    fixture.firstToken.Reset();
    REQUIRE(fixture.tools.Count() == 1);
    CHECK(fixture.tools.At(0).id == "B");
    CHECK(fixture.recorder.lists == lists + 1);
    CHECK(!fixture.session.CanStart("A"));
    CHECK(ErrorOf(fixture.session.Start("A")) == ErrorCode::NotFound);
}

TEST(MeshToolSession_AcceptIsOneUndo) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.session.Start("A"));
    CHECK(fixture.session.ActiveId() == "A");
    CHECK(fixture.recorder.started == 1);
    // 켜는 동안에는 기록할 수 없다.
    CHECK(fixture.first.recordInStart == ErrorCode::NotReady);
    CHECK(fixture.first.commitInStart == ErrorCode::NotReady);
    CHECK(fixture.History().UndoCount() == 1);
    REQUIRE(fixture.Add(fixture.first, 1));
    REQUIRE(fixture.Add(fixture.first, 2));
    CHECK(fixture.History().UndoCount() == 3);

    REQUIRE(fixture.session.AcceptOrComplete());
    CHECK(!fixture.session.IsActive());
    CHECK(fixture.first.alive == 0);
    CHECK(fixture.first.lastEnd == MeshToolEnd::Accept);
    CHECK(fixture.recorder.ended == 1);
    CHECK(fixture.recorder.lastEnd == MeshToolEnd::Accept);
    CHECK(fixture.recorder.idWasKnown);
    CHECK(!fixture.recorder.wasActive);
    // 넘기기와 적용이 항목 하나다.
    CHECK(fixture.Committed() == 101);
    CHECK(fixture.History().UndoCount() == 1);
    CHECK(fixture.History().NextUndoTitle() == "Fake Edit");
    REQUIRE(fixture.History().Undo());
    CHECK(fixture.Committed() == 0);
    CHECK(!fixture.session.IsActive());
    REQUIRE(fixture.History().Redo());
    CHECK(fixture.Committed() == 101);
}

TEST(MeshToolSession_AcceptCanSkipTheAsset) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    fixture.session.SetAppliesOnAccept(false);
    REQUIRE(fixture.session.Start("A"));
    REQUIRE(fixture.session.AcceptOrComplete());
    CHECK(fixture.Committed() == 1);

    // 적용이 실패해도 도구는 끝나고 넘긴 메시는 남는다.
    fixture.session.SetAppliesOnAccept(true);
    fixture.applyError = ErrorCode::CapacityExceeded;
    REQUIRE(fixture.session.Start("A"));
    REQUIRE(fixture.session.AcceptOrComplete());
    CHECK(!fixture.session.IsActive());
    CHECK(fixture.Committed() == 2);
    CHECK(fixture.History().UndoCount() == 2);
}

TEST(MeshToolSession_FailedAcceptKeepsTheTool) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.session.Start("A"));
    REQUIRE(fixture.Add(fixture.first, 5));
    fixture.first.failsAfterCommit = true;
    CHECK(ErrorOf(fixture.session.AcceptOrComplete()) == ErrorCode::CapacityExceeded);
    CHECK(fixture.session.IsActive());
    CHECK(fixture.session.AcceptsInput());
    CHECK(fixture.recorder.ended == 0);
    // 이미 넘긴 것은 되돌아가고 도구 안의 되돌리기는 남는다.
    CHECK(fixture.Committed() == 0);
    REQUIRE(fixture.History().UndoCount() == 2);
    REQUIRE(fixture.History().Undo());
    CHECK(fixture.first.value == 0);
    REQUIRE(fixture.History().Redo());
    CHECK(fixture.first.value == 5);

    fixture.first.failsAfterCommit = false;
    fixture.commitError = ErrorCode::Unsupported;
    CHECK(ErrorOf(fixture.session.AcceptOrComplete()) == ErrorCode::Unsupported);
    CHECK(fixture.session.IsActive());

    fixture.commitError = ErrorCode::None;
    fixture.first.canAccept = false;
    CHECK(ErrorOf(fixture.session.AcceptOrComplete()) == ErrorCode::NotReady);
    CHECK(ErrorOf(fixture.session.End(MeshToolEnd::Complete)) == ErrorCode::InvalidArgument);
    fixture.first.canAccept = true;
    REQUIRE(fixture.session.AcceptOrComplete());
    CHECK(fixture.Committed() == 101);
}

TEST(MeshToolSession_CancelLeavesTheHistoryAsBefore) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.SetCount(fixture.holder.Handle(), 7));
    REQUIRE(fixture.History().UndoCount() == 1);
    REQUIRE(fixture.session.Start("A"));
    REQUIRE(fixture.Add(fixture.first, 1));
    REQUIRE(fixture.SetCount(fixture.session.Settings(), 3));
    REQUIRE(fixture.SetCount(fixture.session.Settings(), 4));
    CHECK(fixture.first.settingsChanges == 2);
    CHECK(fixture.recorder.settings == 2);
    REQUIRE(fixture.Add(fixture.first, 2));
    // 다시 하기 쪽에 있는 것도 떨어진다.
    REQUIRE(fixture.History().Undo());
    CHECK(fixture.History().RedoCount() == 1);

    // 취소의 실패는 도구를 잡아 두지 않는다.
    fixture.first.finishError = ErrorCode::Unsupported;
    REQUIRE(fixture.session.CancelOrComplete());
    CHECK(!fixture.lastSettleKeeps);
    CHECK(!fixture.session.IsActive());
    CHECK(fixture.History().UndoCount() == 1);
    CHECK(fixture.History().RedoCount() == 0);
    CHECK(fixture.Committed() == 7);
}

TEST(MeshToolSession_CompleteForToolsWithoutAccept) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    fixture.first.hasAccept = false;
    REQUIRE(fixture.session.Start("A"));
    CHECK(!fixture.session.CanAccept());
    // 고치는 대로 결과다. 도구가 끝나도 항목이 남는다.
    DynamicMesh mesh(fixture.allocator);
    REQUIRE(mesh.CopyFrom(fixture.mesh));
    REQUIRE(fixture.first.context->Commit(Move(mesh), "Paint"));
    CHECK(fixture.Committed() == 1);
    CHECK(ErrorOf(fixture.session.End(MeshToolEnd::Accept)) == ErrorCode::InvalidArgument);
    REQUIRE(fixture.session.CancelOrComplete());
    CHECK(fixture.first.lastEnd == MeshToolEnd::Complete);
    CHECK(fixture.Committed() == 101);
    CHECK(fixture.History().UndoCount() == 2);
}

TEST(MeshToolSession_StartEndsTheOldTool) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.session.Start("A"));
    REQUIRE(fixture.session.Start("B"));
    CHECK(fixture.session.ActiveId() == "B");
    CHECK(fixture.first.lastEnd == MeshToolEnd::Accept);
    // 에셋에는 적용하지 않는다.
    CHECK(fixture.Committed() == 1);

    fixture.second.canAccept = false;
    REQUIRE(fixture.session.Start("A"));
    CHECK(fixture.second.lastEnd == MeshToolEnd::Cancel);
    CHECK(fixture.Committed() == 1);

    fixture.first.finishError = ErrorCode::Unsupported;
    CHECK(ErrorOf(fixture.session.Start("B")) == ErrorCode::Unsupported);
    CHECK(fixture.session.ActiveId() == "A");

    // 켜지 못한 도구는 흔적을 남기지 않는다.
    fixture.first.finishError = ErrorCode::None;
    REQUIRE(fixture.session.End(MeshToolEnd::Cancel));
    const usize undos = fixture.History().UndoCount();
    const uint32 ended = fixture.recorder.ended;
    fixture.second.startError = ErrorCode::NotReady;
    const uint32 finishes = fixture.second.finishes;
    CHECK(ErrorOf(fixture.session.Start("B")) == ErrorCode::NotReady);
    CHECK(!fixture.session.IsActive());
    CHECK(fixture.second.alive == 0);
    CHECK(fixture.second.finishes == finishes);
    CHECK(fixture.History().UndoCount() == undos);
    CHECK(fixture.recorder.ended == ended);
}

TEST(MeshToolSession_UndoingTheStartCancels) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.session.Start("A"));
    REQUIRE(fixture.Add(fixture.first, 1));
    REQUIRE(fixture.History().Undo());
    REQUIRE(fixture.History().Undo());
    CHECK(fixture.session.IsActive());
    CHECK(!fixture.session.AcceptsInput());
    CHECK(fixture.session.NeedsTick());
    CHECK(!fixture.session.OnPress(Pointer()));
    CHECK(ErrorOf(fixture.Add(fixture.first, 1)) == ErrorCode::NotReady);

    // Tick 전에 다시 하면 도구가 남는다.
    REQUIRE(fixture.History().Redo());
    fixture.session.Tick(0.0);
    REQUIRE(fixture.session.AcceptsInput());
    REQUIRE(fixture.History().Redo());
    CHECK(fixture.first.value == 1);

    REQUIRE(fixture.History().Undo());
    REQUIRE(fixture.History().Undo());
    fixture.session.Tick(0.0);
    CHECK(!fixture.session.IsActive());
    CHECK(fixture.first.lastEnd == MeshToolEnd::Cancel);
    CHECK(fixture.History().UndoCount() == 0);
    CHECK(fixture.History().RedoCount() == 0);
    CHECK(!fixture.session.NeedsTick());
}

// 지금 본이 바뀐 것은 도구가 들을 수 있을 때 한 번 알린다.
TEST(MeshToolSession_TellsTheToolAboutTheCurrentBone) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    fixture.session.NoteCurrentBone();
    REQUIRE(fixture.session.Start("A"));
    CHECK(fixture.first.boneChanges == 0 && !fixture.session.NeedsTick());
    fixture.session.NoteCurrentBone();
    CHECK(fixture.first.boneChanges == 1 && !fixture.session.NeedsTick());

    // 시작이 되돌려져 쉬는 동안의 것은 돌아온 뒤에 알린다.
    REQUIRE(fixture.History().Undo());
    fixture.session.NoteCurrentBone();
    fixture.session.NoteCurrentBone();
    CHECK(fixture.first.boneChanges == 1);
    REQUIRE(fixture.History().Redo());
    CHECK(fixture.session.NeedsTick());
    fixture.session.Tick(0.0);
    CHECK(fixture.first.boneChanges == 2 && !fixture.session.NeedsTick());

    // 도구의 함수 안에서 바뀌면 그 함수가 끝난 뒤의 Tick에서 알린다.
    fixture.first.boneChanges = 0;
    fixture.first.picksOnPress = true;
    CHECK(fixture.session.OnPress(Pointer()));
    fixture.session.Tick(0.0);
    CHECK(fixture.first.boneChanges == 1);
}

// 끝난 도구와 켜지지 못한 도구가 보이던 것은 세션이 거둔다.
TEST(MeshToolSession_AGestureIsOneUndo) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.session.Start("A"));
    fixture.first.gestures = true;
    TransactionHistory& history = fixture.History();
    const usize before = history.UndoCount();
    REQUIRE(fixture.session.OnPress(Pointer()));
    CHECK(fixture.first.context->HasGesture());
    CHECK(ErrorOf(fixture.first.context->BeginGesture("Second")) == ErrorCode::Busy);
    CHECK(!history.Undo());
    CHECK(ErrorOf(history.CheckCommandEntry()) == ErrorCode::Busy);
    // 제스처 안의 기록과 설정은 그 되돌리기에 든다.
    REQUIRE(fixture.Add(fixture.first, 2));
    CHECK(ErrorOf(history.CheckCommandEntry()) == ErrorCode::Busy);
    fixture.session.OnRelease(Pointer());
    CHECK(!fixture.first.context->HasGesture());
    CHECK(history.CheckCommandEntry());
    CHECK(fixture.first.value == 7);
    CHECK(history.UndoCount() == before + 1);
    REQUIRE(history.Undo());
    CHECK(fixture.first.value == 0);
    CHECK(fixture.session.IsActive());
    REQUIRE(history.Redo());
    CHECK(fixture.first.value == 7);

    // 바뀐 것이 없으면 아무것도 남지 않는다.
    REQUIRE(fixture.first.context->BeginGesture("Nothing"));
    fixture.session.OnViewFocusLost();
    CHECK(!fixture.first.context->HasGesture());
    CHECK(history.UndoCount() == before + 1);
}

// 도구는 세션이 닫는 제스처에만 남길 것을 기록하고, 그것도 되돌리기 하나다.
TEST(MeshToolSession_TellsTheToolAboutALostGesture) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.session.Start("A"));
    fixture.first.keepsLostGesture = true;
    TransactionHistory& history = fixture.History();
    const usize before = history.UndoCount();
    REQUIRE(fixture.first.context->BeginGesture("Slide"));
    fixture.first.context->EndGesture();
    fixture.session.OnViewFocusLost();
    CHECK(fixture.first.lostGestures == 0u && history.UndoCount() == before);

    REQUIRE(fixture.first.context->BeginGesture("Slide"));
    fixture.session.OnViewFocusLost();
    CHECK(fixture.first.lostGestures == 1u && !fixture.first.context->HasGesture() &&
          fixture.first.value == 3 && history.UndoCount() == before + 1);
    REQUIRE(history.Undo());
    CHECK(fixture.first.value == 0);
}

TEST(MeshToolSession_EndingKeepsTheStrokeInProgress) {
    for (uint32 way = 0; way < 3; ++way) {
        Fixture fixture;
        REQUIRE(fixture.Start());
        REQUIRE(fixture.session.Start("A"));
        fixture.first.gestures = true;
        // 첫 획이 끝나야 수락할 수 있다.
        fixture.first.canAccept = false;
        REQUIRE(fixture.session.OnPress(Pointer()));
        if (way == 0) {
            REQUIRE(fixture.session.EndIfAble(true));
        } else if (way == 1) {
            REQUIRE(fixture.session.AcceptOrComplete());
        } else {
            REQUIRE(fixture.session.Start("B"));
        }

        CHECK(fixture.first.lostPresses == 1);
        CHECK(fixture.first.alive == 0);
        CHECK(fixture.first.lastEnd == MeshToolEnd::Accept);
        CHECK(fixture.History().CheckIdle());
        CHECK(!fixture.History().ExclusiveInteractionOpen());
    }
}

TEST(MeshToolSession_ToolsEditTheirSettings) {
    Fixture fixture;
    fixture.settingsType = TypeIdOf<EditorMetaOutOfRange>();
    REQUIRE(fixture.Start());
    REQUIRE(fixture.session.Start("A"));
    MeshToolContext& context = *fixture.first.context;
    const usize before = fixture.History().UndoCount();
    const uint32 told = fixture.recorder.settings;
    REQUIRE(context.EditSetting("scale", 2.5f, "Change Scale"));
    CHECK(fixture.ScaleOf(context.Settings()) == 2.5f);
    // 도구가 고친 것이라 도구에는 알리지 않고, 패널에는 알린다.
    CHECK(fixture.first.settingsChanges == 0);
    CHECK(fixture.recorder.settings > told);
    CHECK(fixture.History().UndoCount() == before + 1);

    // 누르고 있는 키의 되풀이는 되돌리기 하나다.
    REQUIRE(context.BeginGesture("Change Scale"));
    REQUIRE(context.EditSetting("scale", 3.5f, "Change Scale"));
    REQUIRE(context.EditSetting("scale", 4.5f, "Change Scale"));
    context.EndGesture();
    CHECK(fixture.History().UndoCount() == before + 2);
    REQUIRE(fixture.History().Undo());
    CHECK(fixture.ScaleOf(context.Settings()) == 2.5f);
    CHECK(fixture.first.settingsChanges > 0);

    CHECK(!context.EditSetting("nothing", 1.0f, "Change Scale"));
    CHECK(fixture.History().CheckIdle());
}

TEST(MeshToolSession_ClearsWhatTheToolShowed) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.session.Start("A"));
    CHECK(fixture.previewClears == 0 && fixture.colorClears == 0);
    REQUIRE(fixture.session.End(MeshToolEnd::Cancel));
    CHECK(fixture.previewClears == 1 && fixture.colorClears == 1);

    fixture.first.startError = ErrorCode::Unsupported;
    CHECK(ErrorOf(fixture.session.Start("A")) == ErrorCode::Unsupported);
    CHECK(fixture.previewClears == 2 && fixture.colorClears == 2);
}

TEST(MeshToolSession_WaitsForABusyHistory) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.session.Start("A"));
    auto open = fixture.History().BeginToken("Other");
    REQUIRE(open);
    REQUIRE(fixture.session.CancelOrComplete());
    CHECK(fixture.session.IsActive());
    CHECK(fixture.session.NeedsTick());
    fixture.session.Tick(0.0);
    CHECK(fixture.session.IsActive());
    CHECK(ErrorOf(fixture.session.Close()) == ErrorCode::Busy);

    // 마지막 요청만 남는다.
    REQUIRE(fixture.session.Start("B"));
    REQUIRE(open.Value().End());
    fixture.session.Tick(0.0);
    CHECK(fixture.session.ActiveId() == "B");
    CHECK(fixture.recorder.ended == 1);

    REQUIRE(fixture.session.Close());
    CHECK(!fixture.session.IsActive());
    CHECK(fixture.second.lastEnd == MeshToolEnd::Cancel);
    CHECK(fixture.History().UndoCount() == 1);
    CHECK(ErrorOf(fixture.session.Start("A")) == ErrorCode::NotReady);
}

// 미뤄 둔 요청은 그 뒤에 바로 한 요청을 덮지 않는다.
TEST(MeshToolSession_ANewRequestReplacesADeferredOne) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.session.Start("A"));
    auto open = fixture.History().BeginToken("Other");
    REQUIRE(open);
    REQUIRE(fixture.session.Start("B"));
    REQUIRE(open.Value().End());
    REQUIRE(fixture.session.End(MeshToolEnd::Cancel));
    CHECK(!fixture.session.NeedsTick());
    fixture.session.Tick(0.0);
    CHECK(!fixture.session.IsActive());
    CHECK(fixture.second.starts == 0);
}

TEST(MeshToolSession_DefersCallsFromTheTool) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    fixture.first.endsOnPress = true;
    REQUIRE(fixture.session.Start("A"));
    CHECK(fixture.session.OnPress(Pointer()));
    CHECK(!fixture.session.IsActive());
    CHECK(fixture.first.lostPresses == 1);

    fixture.first.endsOnPress = false;
    fixture.first.startsOnPress = "B";
    REQUIRE(fixture.session.Start("A"));
    CHECK(fixture.session.OnPress(Pointer()));
    CHECK(fixture.session.ActiveId() == "B");
    // 앞 도구가 받은 누름의 끌기는 새 도구에 가지 않는다.
    fixture.session.OnDrag(Pointer());
    CHECK(fixture.first.drags == 0);
    CHECK(fixture.second.drags == 0);
    CHECK(fixture.session.OnPress(Pointer()));
    fixture.session.OnDrag(Pointer());
    CHECK(fixture.second.drags == 1);
}

TEST(MeshToolSession_KeysEndTheTool) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    CHECK(!SendKey(fixture.session, input::Key::Enter));
    REQUIRE(fixture.session.Start("A"));
    CHECK(!SendKey(fixture.session, input::Key::A));
    CHECK(!SendKey(fixture.session, input::Key::Enter, true));
    fixture.first.canAccept = false;
    CHECK(!SendKey(fixture.session, input::Key::Enter));
    CHECK(fixture.session.IsActive());
    fixture.first.canAccept = true;
    CHECK(SendKey(fixture.session, input::Key::Enter));
    CHECK(!fixture.session.IsActive());
    CHECK(fixture.Committed() == 101);

    fixture.first.takesKeys = true;
    REQUIRE(fixture.session.Start("A"));
    CHECK(SendKey(fixture.session, input::Key::Escape));
    CHECK(fixture.session.IsActive());
    fixture.first.takesKeys = false;
    CHECK(SendKey(fixture.session, input::Key::Escape));
    CHECK(!fixture.session.IsActive());
    CHECK(fixture.first.lastEnd == MeshToolEnd::Cancel);
}

TEST(MeshToolSession_RemembersTheSettings) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.session.Start("A"));
    const ObjectHandle first = fixture.session.Settings();
    REQUIRE(fixture.SetCount(first, 42));
    REQUIRE(fixture.session.End(MeshToolEnd::Cancel));
    CHECK(fixture.session.Settings().IsNull());
    CHECK(fixture.CountOf(first) == -1);

    // 도구마다 따로 남는다.
    REQUIRE(fixture.session.Start("B"));
    CHECK(fixture.CountOf(fixture.session.Settings()) == 0);
    REQUIRE(fixture.session.Start("A"));
    CHECK(fixture.session.Settings() != first);
    CHECK(fixture.CountOf(fixture.session.Settings()) == 42);

    // 다른 창의 세션도 지난번 값을 받는다.
    REQUIRE(fixture.session.End(MeshToolEnd::Cancel));
    MeshToolSession other(fixture.allocator, fixture.tools, fixture);
    REQUIRE(other.Open());
    REQUIRE(other.Start("A"));
    CHECK(fixture.CountOf(other.Settings()) == 42);
    CHECK(!fixture.session.IsActive());
}

TEST(MeshToolSession_UnregisterCancelsTheTool) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.session.Start("A"));
    fixture.firstToken.Reset();
    CHECK(!fixture.session.IsActive());
    CHECK(fixture.first.lastEnd == MeshToolEnd::Cancel);

    // 기록부가 바쁘면 쉬게 된 뒤 끝난다.
    REQUIRE(fixture.session.Start("B"));
    auto open = fixture.History().BeginToken("Other");
    REQUIRE(open);
    fixture.secondToken.Reset();
    CHECK(fixture.session.IsActive());
    REQUIRE(open.Value().End());
    fixture.session.Tick(0.0);
    CHECK(!fixture.session.IsActive());
    CHECK(fixture.second.alive == 0);
}

TEST(MeshToolSession_CancelsWhenTheStartStepIsGone) {
    // 항목 둘만 남는 기록부다. 시작 단계가 밀려나도 취소된다.
    Fixture fixture({.maxTransactions = 2});
    REQUIRE(fixture.Start());
    REQUIRE(fixture.session.Start("A"));
    REQUIRE(fixture.Add(fixture.first, 1));
    REQUIRE(fixture.Add(fixture.first, 2));
    REQUIRE(fixture.Add(fixture.first, 3));
    REQUIRE(fixture.History().UndoCount() == 2);
    REQUIRE(fixture.session.CancelOrComplete());
    CHECK(!fixture.session.IsActive());
    CHECK(fixture.History().UndoCount() == 0);
}

TEST(MeshToolSession_ListenerLeavesDuringACall) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    Recorder later;
    REQUIRE(fixture.session.AddListener(later));
    CHECK(ErrorOf(fixture.session.AddListener(later)) == ErrorCode::AlreadyExists);
    fixture.recorder.leaves = true;
    REQUIRE(fixture.session.Start("A"));
    REQUIRE(fixture.session.End(MeshToolEnd::Cancel));
    CHECK(fixture.recorder.ended == 1);
    CHECK(later.ended == 1);
    REQUIRE(fixture.session.Start("A"));
    CHECK(fixture.recorder.started == 1);
    CHECK(later.started == 2);
    fixture.session.RemoveListener(later);
}

} // namespace

} // namespace mesh_tool_session_tests_file
