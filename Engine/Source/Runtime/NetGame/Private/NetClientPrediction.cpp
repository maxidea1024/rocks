#include "NetClientPrediction.h"

#include "NetWorldReceiver.h"

#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <World/MovementEventHold.h>

namespace rocks::net {

NetStepContext NetClientPrediction::StepAt(const Scene& scene, NetTick tick,
                                           NetStepFlags flags) noexcept {
    return {.tick = tick.value,
            .deltaSeconds = static_cast<float>(scene.stepSeconds),
            .stepTimeSeconds = static_cast<double>(tick.value) * scene.stepSeconds,
            .flags = flags};
}

void NetClientPrediction::RunStep(Scene& scene, const NetControlLayout& layout,
                                  const NetSchemaTable& schemas, NetTick tick,
                                  NetInputHistory& inputs) noexcept {
    isStopped_ = false;
    // 건너뛴 tick을 서버는 이쪽의 마지막 입력을 되풀이해 돌린다. 그때의 구성원으로 똑같이 한다.
    const uint32 missing = plan_.Begin(tick);
    for (uint32 left = missing; left != 0 && !isStopped_; --left) {
        const NetTick passed(tick.value - left);
        scene.steps.BeginRerun();
        control_.Replay(scene.steps, StepAt(scene, passed, NetStepFlags::FirstRun),
                        scene.references, nullptr, &inputs.Begin(passed));
        CaptureAndRecord(scene, passed, false);
    }

    if (isStopped_) {
        return;
    }

    if (missing != 0) {
        scene.steps.BeginRerun();
    }

    control_.Sync(scene.steps, layout, schemas, scene.references);
    version_ = layout.version;
    NetObjectReference parts[NetMaxInputMembers];
    usize count = 0;
    for (const NetClientControl::Member& member : control_.Members()) {
        parts[count++] = member.told.object;
    }

    // 객체가 나중에 생기거나 다시 만들어질 수 있으므로 스텝마다 말한다.
    scene.replication.SetPredicted(Span<const NetObjectReference>(parts, count));
    TellSelfMoved(scene);
    isStepping_ = true;
    control_.Run(scene.steps, layout, schemas, StepAt(scene, tick, NetStepFlags::None),
                 scene.references, inputs.Begin(tick));
}

void NetClientPrediction::TellSelfMoved(Scene& scene) const noexcept {
    if (scene.receiver == nullptr) {
        return;
    }

    ObjectHandle moved[NetMaxInputMembers];
    usize count = 0;
    for (const NetClientControl::Member& member : control_.Members()) {
        const ObjectHandle actor = scene.steps.FindMovedRoot(member.object);
        bool isKnown = actor.IsNull();
        for (usize at = 0; at < count; ++at) {
            isKnown = isKnown || moved[at] == actor;
        }

        if (!isKnown) {
            moved[count++] = actor;
        }
    }

    scene.receiver->SetSelfMoved(Span<const ObjectHandle>(moved, count));
}

void NetClientPrediction::EndStep(Scene& scene) noexcept {
    // 스텝이 접속을 끊었으면 적을 것이 없다.
    if (isStepping_ && !isStopped_) {
        Record(scene, plan_.Newest(), true);
    }

    isStepping_ = false;
}

void NetClientPrediction::CaptureAndRecord(Scene& scene, NetTick tick, bool isReal) noexcept {
    for (const NetClientControl::Member& member : control_.Members()) {
        if (!isStopped_) {
            (void)scene.steps.Capture(member.object);
        }
    }

    if (!isStopped_) {
        Record(scene, tick, isReal);
    }
}

void NetClientPrediction::Record(Scene& scene, NetTick tick, bool isReal) noexcept {
    const NetValueContext values{.stats = scene.stats};
    const Span<const NetClientControl::Member> members = control_.Members();
    bool isSettled[NetMaxInputMembers] = {};
    Cell& cell = CellOf(tick);
    cell.tick = tick;
    cell.isReal = isReal;
    cell.count = 0;
    for (usize index = 0; index < members.Size(); ++index) {
        // 적지 못한 것은 견줄 때 모두 다른 것으로 본다.
        if (cell.count == cell.entries.Size() && !cell.entries.TryEmplaceBack()) {
            continue;
        }

        Entry& entry = cell.entries[cell.count];
        entry.object = members[index].told.object;
        const auto settled = scene.replication.CapturePredicted(entry.object, entry.state, values);
        if (settled) {
            ++cell.count;
            isSettled[index] = settled.Value();
        }
    }

    // 여기서부터 게임 코드가 돈다.
    for (usize index = 0; index < members.Size() && !isStopped_; ++index) {
        if (isSettled[index]) {
            (void)scene.steps.Restore(members[index].object);
        }
    }
}

void NetClientPrediction::NoteMiss(Scene& scene, const NetControlReport& report,
                                   const NetObjectReference& object, const NetPredictedState& state,
                                   usize field) noexcept {
    NetPredictionMiss* slot = nullptr;
    if (misses_.Size() < MaxMisses) {
        if (!misses_.TryEmplaceBack()) {
            return;
        }

        slot = &misses_.Last();
    } else {
        slot = &misses_[nextMiss_];
        nextMiss_ = (nextMiss_ + 1) % MaxMisses;
    }

    NetPredictionMiss& miss = *slot;
    miss.tick = report.tick;
    miss.object = object;
    miss.field = static_cast<uint32>(field);
    miss.usedInput = report.usedInput;
    miss.ranTicks = 0;
    ++freshMisses_;
    // 글은 진단일 뿐이라 메모리가 모자라면 비운다.
    const auto describe = [&](const NetPredictedState* value, String& out) noexcept {
        StringBuilder<> text(NetAllocator());
        if (!scene.replication.DescribePredicted(object, field, value, text) ||
            !out.TryAssign(text.View())) {
            out.Clear();
        }
    };
    describe(&state, miss.predicted);
    describe(nullptr, miss.received);
    const SharedPtr<const NetTypeSchema> schema = scene.replication.TypeOf(object);
    if (!schema || !miss.name.TryAssign(schema->Schema().Fields()[field].name)) {
        miss.name.Clear();
    }
}

bool NetClientPrediction::IsSameState(Scene& scene, const NetClientControl::Member& member,
                                      const NetPredictedState& state, usize field) noexcept {
    Span<const uint8> ours;
    Span<const uint8> theirs;
    const SharedPtr<const NetTypeSchema> schema = scene.replication.TypeOf(member.told.object);
    return schema &&
           scene.replication.FindPredictedBytes(member.told.object, field, state, ours, theirs) &&
           scene.steps.IsSameState(member.object, schema->Schema().Fields()[field].name, ours,
                                   theirs);
}

Result<bool> NetClientPrediction::FindMisses(Scene& scene,
                                             const NetControlReport& report) noexcept {
    const NetValueContext values{.stats = scene.stats};
    const Cell& cell = CellOf(report.tick);
    const NetPredictedState nothing;
    bool hasMissed = false;
    freshMisses_ = 0;
    for (const NetClientControl::Member& member : control_.Members()) {
        const NetPredictedState* state = &nothing;
        for (uint32 at = 0; cell.tick == report.tick && at < cell.count; ++at) {
            if (cell.entries[at].object == member.told.object) {
                state = &cell.entries[at].state;
            }
        }

        const auto wrong = scene.replication.FindMispredicted(member.told.object, *state, values);
        if (!wrong) {
            if (wrong.Error() == ErrorCode::NotFound) {
                continue; // 그사이 없어졌다
            }

            return Result<bool>::Failure(wrong.Error());
        }

        for (usize field = 0; !wrong.Value().IsEmpty() && field < NetMaxSchemaFields; ++field) {
            if (!wrong.Value().Test(field)) {
                continue;
            }

            const bool isSame = IsSameState(scene, member, *state, field);
            if (isStopped_) {
                return Result<bool>::Success(false); // 게임 코드가 접속을 끝냈다
            }

            if (!isSame) {
                hasMissed = true;
                NoteMiss(scene, report, member.told.object, *state, field);
            }
        }
    }

    return Result<bool>::Success(hasMissed);
}

bool NetClientPrediction::Reconcile(Scene& scene, const NetControlReport& report,
                                    NetInputHistory& inputs) noexcept {
    if (!plan_.ShouldCompare(report, version_, NetTick(scene.replication.PredictedTick()))) {
        return false;
    }

    const auto missed = FindMisses(scene, report);
    if (!missed || isStopped_) {
        return false; // 다음에 다시 견준다
    }

    if (!missed.Value()) {
        plan_.NoteMatched(report.tick);
        return false;
    }

    const NetValueContext values{.stats = scene.stats};
    NetPredictionRepair repair = plan_.RepairFor(report.tick);
    uint32 ran = 0;
    bool isPlaced = false;
    scene.steps.BeginRepair(report.tick.value);
    {
        // 첫 실행에서 이미 알린 hit과 overlap을 되풀이하지 않는다.
        MovementEventHold held(scene.world);
        isRepairing_ = true;
        isPlaced = static_cast<bool>(scene.replication.BeginReconcile(values));
        if (isPlaced) {
            for (const NetClientControl::Member& member : control_.Members()) {
                if (!isStopped_) {
                    (void)scene.steps.Restore(member.object);
                }
            }

            if (repair == NetPredictionRepair::Rerun) {
                ran = Rerun(scene, report.tick, inputs, repair);
            }
        }

        // 필드의 통지를 듣는 코드가 옮긴 것은 처음 있는 일이다.
        held.Release();
        if (!isStopped_) {
            isRepairing_ = false;
            scene.replication.EndReconcile(values);
        }
    }

    scene.steps.EndRepair(isPlaced && !isStopped_ && repair == NetPredictionRepair::Rerun);
    if (!isPlaced) {
        return false; // 다음에 다시 한다
    }

    plan_.NoteRepaired(report.tick, repair, ran);
    for (usize at = 0; at < math::Min(freshMisses_, misses_.Size()); ++at) {
        misses_[(nextMiss_ + misses_.Size() - 1 - at) % misses_.Size()].ranTicks = ran;
    }

    return true;
}

uint32 NetClientPrediction::Rerun(Scene& scene, NetTick tick, NetInputHistory& inputs,
                                  NetPredictionRepair& repair) noexcept {
    uint32 ran = 0;
    for (NetTick next = tick + 1; next <= plan_.Newest() && !isStopped_; ++next) {
        const NetInputPieces* const pieces = inputs.Find(next);
        const Cell& cell = CellOf(next);
        if (pieces == nullptr || cell.tick != next) {
            repair = NetPredictionRepair::Snap;
            break;
        }

        const bool isReal = cell.isReal;
        const NetStepFlags flags = isReal ? NetStepFlags::Resimulating | NetStepFlags::InputReal
                                          : NetStepFlags::Resimulating;
        scene.steps.BeginRerun();
        control_.Replay(scene.steps, StepAt(scene, next, flags), scene.references, pieces);
        ++ran;
        CaptureAndRecord(scene, next, isReal);
    }

    return ran;
}

void NetClientPrediction::Stop(NetClientReplication& replication) noexcept {
    isStopped_ = true;
    if (isRepairing_) {
        isRepairing_ = false;
        replication.EndReconcile({});
    }

    replication.EndPrediction();
    // 적어 둔 것이 schema를 가리킨다. 그것은 World와 함께 없어진다.
    for (Cell& cell : cells_) {
        cell.tick = {};
        cell.count = 0;
        cell.entries.Clear();
    }
}

} // namespace rocks::net
