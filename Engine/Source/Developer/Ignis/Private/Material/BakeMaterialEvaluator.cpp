#include "BakeMaterialEvaluator.h"

#include "BakeMaterialContextValues.h"
#include "BakeMaterialEvalCommon.h"
#include "BakeMaterialEvalFunctions.h"
#include "BakeMaterialOperations.h"

#include <MaterialCompiler/MaterialIrModule.h>
#include <Platform/FloatingPointEnvironment.h>

namespace rocks::bake_material_evaluator {

namespace {

using material::IrFrequency;
using material::IrOp;

constexpr uint8 Unmarked = 0;
constexpr uint8 Marked = 1;
constexpr uint8 StageOperands = 0;
constexpr uint8 StageCompute = 1;
constexpr uint8 StageBranchSides = 2;
constexpr uint32 BranchCondition = 0;
constexpr uint32 BranchTrue = 1;
constexpr uint32 BranchFalse = 2;
// Visit이 처음 쌓는 뿌리 프레임 수다.
constexpr usize RootFrames = 1;
// 대표 노멀(Float3)과 CustomizedUv(Float2) 성분 수다.
constexpr uint8 NormalComponents = 3;
constexpr uint8 TexCoordComponents = 2;
// 대표 노멀 결과가 없을 때의 값 (0, 0, 1)의 z 성분 번호다.
constexpr uint32 NormalZ = 2;
// 대표 노멀 칸과 부호 칸의 word 수다(늘 넓다).
constexpr usize NormalWords =
    static_cast<usize>(NormalComponents) * bake_material::BakeMaterialLanes;
constexpr usize SignWords = bake_material::BakeMaterialLanes;
// 상수 블록 float4 하나의 float 수다.
constexpr usize ConstantVectorComponents = 4;

// 표본점마다 바뀌는 빈도다(칸 64개 — 14.9.2절 "묶음").
bool VariesPerLane(IrFrequency frequency) noexcept {
    return frequency == IrFrequency::Vertex || frequency == IrFrequency::Pixel;
}

// 칸 하나가 차지하는 word 수다.
usize SlotWords(const bake_material::BakeMaterialSlot& slot) noexcept {
    return slot.wide ? static_cast<usize>(slot.width) * bake_material::BakeMaterialLanes
                     : slot.width;
}

// 행렬이 아닌 Float components 벡터인가다.
bool IsFloatVector(const material::IrType& type, uint8 components) noexcept {
    return type.scalar == material::IrScalar::Float && type.rows == 1 &&
           type.components == components;
}

// 칸 수 laneCount의 칸 bit다.
uint64 LaneBits(uint32 laneCount) noexcept {
    return laneCount >= bake_material::BakeMaterialLanes ? bake_material::AllBakeMaterialLanes
                                                         : (uint64{1} << laneCount) - 1;
}

// 켜진 칸의 quad 네 칸을 모두 켠다(미분은 quad 네 칸을 읽는다).
uint64 ExpandToQuads(uint64 mask) noexcept {
    constexpr uint32 Side = bake_material::BakeMaterialGridSide;
    uint64 expanded = 0;
    for (uint32 lane = 0; lane < bake_material::BakeMaterialLanes; ++lane) {
        if (((mask >> lane) & 1u) == 0) {
            continue;
        }

        const uint32 x = (lane % Side) & ~1u;
        const uint32 y = (lane / Side) & ~1u;
        for (uint32 dy = 0; dy < bake_material::BakeMaterialQuadLanes; ++dy) {
            for (uint32 dx = 0; dx < bake_material::BakeMaterialQuadLanes; ++dx) {
                expanded |= uint64{1} << ((y + dy) * Side + x + dx);
            }
        }
    }

    return expanded;
}

} // namespace

} // namespace rocks::bake_material_evaluator

namespace rocks::bake_material {

BakeMaterialEvaluator::BakeMaterialEvaluator(Allocator& allocator) noexcept
    : roots_(allocator), constants_(allocator), constantLeaves_(allocator),
      constantMembers_(allocator), choices_(allocator), pixelReach_(allocator),
      vertexReach_(allocator), computed_(allocator), slots_(allocator), words_(allocator),
      vertexValues_(allocator), vertexRoots_(allocator), cornerSlots_(allocator),
      cornerWords_(allocator), normalWords_(allocator), pendings_(allocator),
      pendingMasks_(allocator), stack_(allocator) {
}

Result<void> BakeMaterialEvaluator::Prepare(const material::IrModule& module,
                                            Span<const material::IrValueId> roots,
                                            const BakeContextTable& table,
                                            const BakeMaterialEvaluatorOptions& options) noexcept {
    prepared_ = false;
    failedValue_ = material::NoIrValue;
    const uint32 pixelNormal = PixelNormalContextIndex();
    const uint32 reflection = ReflectionVectorContextIndex();
    if (pixelNormal >= table.Size() || reflection >= table.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const auto evaluated = [&table](uint32 context) noexcept {
        return table.Rule(context).source == BakeContextSource::Evaluator ? context
                                                                          : NoContextIndex;
    };
    pixelNormalContext_ = evaluated(pixelNormal);
    reflectionContext_ = evaluated(reflection);
    values_ = module.Values();
    options_ = options;
    if (auto found = FindConstantBlock(module); !found) {
        return found;
    }

    if (auto found = FindBakeFixedChoices(values_, table, choices_); !found) {
        return found;
    }

    if (auto marked = MarkStages(module, roots, table); !marked) {
        return marked;
    }

    if (auto allocated = AllocateSlots(table); !allocated) {
        return allocated;
    }

    if (auto staged = AllocateStageSlots(); !staged) {
        return staged;
    }

    prepared_ = true;
    return Result<void>::Success();
}

Result<void> BakeMaterialEvaluator::FindConstantBlock(const material::IrModule& module) noexcept {
    const usize count = values_.Size();
    for (usize index = count; index > 0; --index) {
        const material::IrValueId id = static_cast<material::IrValueId>(index - 1);
        const material::IrValue& value = values_[id];
        bool valid = value.operandCount <= material::MaxIrOperands;
        for (uint32 at = 0; valid && at < value.operandCount; ++at) {
            valid = value.operands[at] < id;
        }

        if (!valid) {
            failedValue_ = id;
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (auto built = material::BuildMaterialConstants(module, constants_); !built) {
        return built;
    }

    if (auto sized = constantLeaves_.TryResize(count); !sized) {
        return sized;
    }

    if (auto sized = constantMembers_.TryResize(count); !sized) {
        return sized;
    }

    for (usize id = 0; id < count; ++id) {
        constantLeaves_[id] = 0;
        constantMembers_[id] = 0;
    }

    for (usize index = 0; index < constants_.members.Size(); ++index) {
        const material::IrValueId id = constants_.members[index].value;
        if (constantLeaves_[id] == 0) {
            constantLeaves_[id] = 1;
            constantMembers_[id] = static_cast<uint32>(index);
        }
    }

    return Result<void>::Success();
}

Result<void> BakeMaterialEvaluator::MarkStages(const material::IrModule& module,
                                               Span<const material::IrValueId> roots,
                                               const BakeContextTable& table) noexcept {
    namespace evaluator = bake_material_evaluator;
    const usize count = values_.Size();
    if (auto found = FindBakeMaterialStageResults(module, results_); !found) {
        return found;
    }

    // 결과 형 계약이다(픽셀 TexCoord는 CustomizedUv 두 성분, 대표 노멀은 세 성분을 읽는다).
    for (const material::IrValueId customized : results_.customizedUvs) {
        if (customized != material::NoIrValue &&
            !evaluator::IsFloatVector(values_[customized].type, evaluator::TexCoordComponents)) {
            failedValue_ = customized;
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (results_.normal != material::NoIrValue &&
        !evaluator::IsFloatVector(values_[results_.normal].type, evaluator::NormalComponents)) {
        failedValue_ = results_.normal;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    roots_.Clear();
    if (auto reserved = roots_.TryReserve(roots.Size()); !reserved) {
        return reserved;
    }

    if (auto sized = pixelReach_.TryResize(count); !sized) {
        return sized;
    }

    if (auto sized = vertexReach_.TryResize(count); !sized) {
        return sized;
    }

    for (usize id = 0; id < count; ++id) {
        pixelReach_[id] = evaluator::Unmarked;
        vertexReach_[id] = evaluator::Unmarked;
    }

    for (const material::IrValueId root : roots) {
        if (root >= count) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        (void)roots_.TryPushBack(root);
        pixelReach_[root] = evaluator::Marked;
    }

    // 픽셀 닿음(Interpolate에서 멈춤)이다. PixelNormal이나 ReflectionVector가 닿으면 Normal 결과를
    // 더한다(대표 노멀).
    material::IrValueId violation = PropagateBakeMaterialReach(
        values_, pixelReach_.View(), true, constantLeaves_.View(), choices_.View());
    if (violation != material::NoIrValue) {
        failedValue_ = violation;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    normalRoot_ = material::NoIrValue;
    evaluatorValue_ = FindReachedEvaluatorContext(values_, pixelReach_.View(), table);
    if (evaluatorValue_ != material::NoIrValue && results_.normal != material::NoIrValue) {
        normalRoot_ = results_.normal;
        pixelReach_[normalRoot_] = evaluator::Marked;
        violation = PropagateBakeMaterialReach(values_, pixelReach_.View(), true,
                                               constantLeaves_.View(), choices_.View());
        if (violation != material::NoIrValue) {
            failedValue_ = violation;
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // 정점 닿음이다. 정점 루트는 퍼뜨리기 전 표시다.
    MarkBakeMaterialVertexRoots(values_, pixelReach_.View(), results_, TexCoordContextIndex(),
                                options_.pixelTexCoordSource, vertexReach_.View());
    usize rootCount = 0;
    for (const uint8 mark : vertexReach_) {
        rootCount += mark != evaluator::Unmarked ? 1 : 0;
    }

    vertexRoots_.Clear();
    if (auto reserved = vertexRoots_.TryReserve(rootCount); !reserved) {
        return reserved;
    }

    for (usize id = 0; id < count; ++id) {
        if (vertexReach_[id] != evaluator::Unmarked) {
            (void)vertexRoots_.TryPushBack(static_cast<material::IrValueId>(id));
        }
    }

    violation = PropagateBakeMaterialReach(values_, vertexReach_.View(), false,
                                           constantLeaves_.View(), choices_.View());
    if (violation != material::NoIrValue) {
        failedValue_ = violation;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 정점 닿음의 빈도 Pixel 값(미분·픽셀 전용 문맥 값·Pending·Interpolate)은 계약 위반이다(번역기
    // StageViolation — 조용히 0으로 두지 않는다).
    usize vertexCount = 0;
    usize pendingCount = 0;
    for (usize id = 0; id < count; ++id) {
        const material::IrValue& value = values_[id];
        if (vertexReach_[id] != evaluator::Unmarked) {
            if (value.frequency == material::IrFrequency::Pixel) {
                failedValue_ = static_cast<material::IrValueId>(id);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            ++vertexCount;
        }

        if (pixelReach_[id] != evaluator::Unmarked && value.op == evaluator::IrOp::Pending) {
            ++pendingCount;
        }
    }

    vertexValues_.Clear();
    pendings_.Clear();
    if (auto reserved = vertexValues_.TryReserve(vertexCount); !reserved) {
        return reserved;
    }

    if (auto reserved = pendings_.TryReserve(pendingCount); !reserved) {
        return reserved;
    }

    for (usize id = 0; id < count; ++id) {
        const material::IrValueId valueId = static_cast<material::IrValueId>(id);
        const material::IrValue& value = values_[id];
        if (vertexReach_[id] != evaluator::Unmarked) {
            (void)vertexValues_.TryPushBack(valueId);
        }

        if (pixelReach_[id] != evaluator::Unmarked && value.op == evaluator::IrOp::Pending) {
            (void)pendings_.TryPushBack(valueId);
        }

        // Library는 형을 호출자가 정하므로 서명 테이블과 대조한다(14.9.2절 "형 계약").
        const bool reached =
            pixelReach_[id] != evaluator::Unmarked || vertexReach_[id] != evaluator::Unmarked;
        if (reached && value.op == evaluator::IrOp::Library &&
            !LibrarySignatureMatches(values_, value)) {
            failedValue_ = valueId;
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }
    }

    return Result<void>::Success();
}

Result<void> BakeMaterialEvaluator::AllocateSlots(const BakeContextTable& table) noexcept {
    namespace evaluator = bake_material_evaluator;
    const usize count = values_.Size();
    if (auto sized = slots_.TryResize(count); !sized) {
        return sized;
    }

    // 쌓기 칸 상한: Visit은 뿌리마다 빈 쌓기 칸에서 뿌리 프레임 하나로 시작하고, 값마다 피연산자를
    // 한 번만 쌓는다(같은 값의 두 칸이 동시에 펼쳐지지 않는다 — 순환이 없다). 그래서 뿌리 프레임
    // 하나 + 닿은 값의 피연산자 수 합이다.
    usize stackLimit = evaluator::RootFrames;
    usize total = 0;
    for (usize id = 0; id < count; ++id) {
        slots_[id] = BakeMaterialSlot{};
        if (pixelReach_[id] == evaluator::Unmarked && vertexReach_[id] == evaluator::Unmarked) {
            continue;
        }

        // 빈도가 Vertex·Pixel이거나, 표본점마다 다른 문맥 값이거나(view 격자 값의 IR 빈도는
        // Instance다 — 14.9.3절), 넓은 피연산자를 가진 값이 넓다.
        const material::IrValue& value = values_[id];
        bool wide = evaluator::VariesPerLane(value.frequency) ||
                    (value.op == evaluator::IrOp::Extern && value.immediate[0] < table.Size() &&
                     table.Rule(static_cast<usize>(value.immediate[0])).perLane);
        // 상수 블록 값은 피연산자를 읽지 않는 묶음 공통 한 칸이다.
        const uint32 operands = constantLeaves_[id] != 0 ? 0 : value.operandCount;
        for (uint32 at = 0; at < operands; ++at) {
            wide = wide || slots_[value.operands[at]].wide;
        }

        slots_[id].width = EvalWidth(value.type);
        slots_[id].wide = wide;
        total += evaluator::SlotWords(slots_[id]);
        stackLimit += operands;
    }

    if (auto sized = words_.TryResize(total); !sized) {
        return sized;
    }

    for (uint32& word : words_) {
        word = 0;
    }

    usize offset = 0;
    for (usize id = 0; id < count; ++id) {
        if (pixelReach_[id] == evaluator::Unmarked && vertexReach_[id] == evaluator::Unmarked) {
            continue;
        }

        slots_[id].words = words_.Data() + offset;
        offset += evaluator::SlotWords(slots_[id]);
    }

    if (auto sized = computed_.TryResize(count); !sized) {
        return sized;
    }

    if (auto sized = stack_.TryResize(stackLimit); !sized) {
        return sized;
    }

    return Result<void>::Success();
}

Result<void> BakeMaterialEvaluator::AllocateStageSlots() noexcept {
    namespace evaluator = bake_material_evaluator;
    const usize count = values_.Size();

    // 꼭짓점 칸: 정점 루트마다 꼭짓점 셋(정점 묶음은 첫 칸만 쓴다).
    if (auto sized = cornerSlots_.TryResize(BakeMaterialCorners * count); !sized) {
        return sized;
    }

    for (BakeMaterialSlot& slot : cornerSlots_) {
        slot = BakeMaterialSlot{};
    }

    usize cornerTotal = 0;
    for (const material::IrValueId root : vertexRoots_) {
        cornerTotal += evaluator::SlotWords(slots_[root]) * BakeMaterialCorners;
    }

    if (auto sized = cornerWords_.TryResize(cornerTotal); !sized) {
        return sized;
    }

    for (uint32& word : cornerWords_) {
        word = 0;
    }

    usize offset = 0;
    for (uint32 corner = 0; corner < BakeMaterialCorners; ++corner) {
        for (const material::IrValueId root : vertexRoots_) {
            BakeMaterialSlot& slot = cornerSlots_[corner * count + root];
            slot = slots_[root];
            slot.words = cornerWords_.Data() + offset;
            offset += evaluator::SlotWords(slot);
        }
    }

    // 대표 노멀 칸과 부호 칸, 하늘 용도의 카메라·반사 벡터 칸이다(PixelNormal이나
    // ReflectionVector가 닿을 때만).
    stage_ = BakeMaterialStageState{};
    signSlot_ = BakeMaterialSlot{};
    cameraSlot_ = BakeMaterialSlot{};
    normalWords_.Clear();
    if (evaluatorValue_ != material::NoIrValue) {
        constexpr usize CameraFirst = evaluator::NormalWords + evaluator::SignWords;
        constexpr usize ReflectionFirst = CameraFirst + evaluator::NormalWords;
        const bool reflects = reflectionContext_ != NoContextIndex;
        if (auto sized = normalWords_.TryResize(reflects ? ReflectionFirst + evaluator::NormalWords
                                                         : CameraFirst);
            !sized) {
            return sized;
        }

        for (uint32& word : normalWords_) {
            word = 0;
        }

        stage_.pixelNormal =
            BakeMaterialSlot{normalWords_.Data(), evaluator::NormalComponents, true};
        signSlot_ = BakeMaterialSlot{normalWords_.Data() + evaluator::NormalWords, 1, true};
        if (reflects) {
            cameraSlot_ = BakeMaterialSlot{normalWords_.Data() + CameraFirst,
                                           evaluator::NormalComponents, true};
            stage_.reflection = BakeMaterialSlot{normalWords_.Data() + ReflectionFirst,
                                                 evaluator::NormalComponents, true};
        }
    }

    // 부호 공급 호출 값이다(TwoSidedSign — Float1, 빈도 Pixel, 인자 없음). 픽셀 전용 문맥 값이라
    // lowering이 주는 빈도와 같다(LoweringContext.cpp:604–606).
    twoSidedSign_ = material::IrValue{};
    twoSidedSign_.op = evaluator::IrOp::Extern;
    twoSidedSign_.frequency = material::IrFrequency::Pixel;
    twoSidedSign_.immediate[0] = TwoSidedSignContextIndex();
    cameraVector_ = twoSidedSign_;
    cameraVector_.type = material::IrFloat(evaluator::NormalComponents);
    cameraVector_.immediate[0] = CameraVectorContextIndex();

    pendingMasks_.Clear();
    if (!pendings_.IsEmpty()) {
        if (auto sized = pendingMasks_.TryResize(count * pendings_.Size()); !sized) {
            return sized;
        }

        for (uint64& mask : pendingMasks_) {
            mask = 0;
        }
    }

    stage_.texCoordContext = TexCoordContextIndex();
    stage_.pixelNormalContext = pixelNormalContext_;
    stage_.reflectionContext = reflectionContext_;
    stage_.texCoordSource = options_.pixelTexCoordSource;
    for (uint32 channel = 0; channel < BakeMaterialTexCoordChannels; ++channel) {
        stage_.customizedUvs[channel] = results_.customizedUvs[channel];
    }

    for (uint32 corner = 0; corner < BakeMaterialCorners; ++corner) {
        stage_.corners[corner] =
            Span<const BakeMaterialSlot>(cornerSlots_.Data() + corner * count, count);
    }

    return Result<void>::Success();
}

Result<void> BakeMaterialEvaluator::Evaluate(const BakeMaterialBatch& batch,
                                             BakeMaterialInputs& inputs) noexcept {
    failedValue_ = material::NoIrValue;
    if (!prepared_ || batch.laneCount == 0 || batch.laneCount > BakeMaterialLanes) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 미분은 quad의 네 칸을 모두 읽는다.
    if (batch.kind == BakeMaterialBatchKind::PointQuad && batch.laneCount != BakeMaterialLanes) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (batch.Interpolates() && !vertexRoots_.IsEmpty() && batch.barycentrics == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    batch_ = batch;
    batch_.corner = NoBakeMaterialCorner;
    inputs_ = &inputs;
    status_ = ErrorCode::None;
    stage_.vertexStage = false;
    stage_.cornerCount = 0;
    for (uint8& mark : computed_) {
        mark = bake_material_evaluator::Unmarked;
    }

    // 결정적 부동소수 환경(nearest-even, 비정규 수 보존 — 14.9.2절 "결정성", IGD50) 안에서
    // 계산한다.
    platform::RunWithDeterministicFloatingPoint(
        [](void* context) noexcept { static_cast<BakeMaterialEvaluator*>(context)->EvaluateAll(); },
        this);
    inputs_ = nullptr;
    return status_ == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(status_);
}

BakeMaterialSlot BakeMaterialEvaluator::Slot(material::IrValueId id) const noexcept {
    return id < slots_.Size() ? slots_[id] : BakeMaterialSlot{};
}

void BakeMaterialEvaluator::EvaluateAll() noexcept {
    // 평가 순서(14.9.2절 IG4a2b): 정점 단계 → (보간은 픽셀 값이 읽을 때) → 대표 노멀 → 저장 루트.
    if (auto vertex = EvaluateVertexStage(); !vertex) {
        status_ = vertex.Error();
        return;
    }

    if (evaluatorValue_ != material::NoIrValue) {
        if (auto normal = EvaluatePixelNormal(); !normal) {
            status_ = normal.Error();
            return;
        }

        if (reflectionContext_ != NoContextIndex) {
            if (auto reflection = EvaluateReflection(); !reflection) {
                status_ = reflection.Error();
                return;
            }
        }
    }

    for (const material::IrValueId root : roots_) {
        if (auto visited = Visit(root); !visited) {
            status_ = visited.Error();
            return;
        }
    }

    if (!pendings_.IsEmpty()) {
        if (auto checked = CheckPending(); !checked) {
            status_ = checked.Error();
        }
    }
}

Result<void> BakeMaterialEvaluator::EvaluateVertexStage() noexcept {
    namespace evaluator = bake_material_evaluator;
    const bool hasCorners = batch_.Interpolates();
    const usize count = values_.Size();
    stage_.cornerCount = vertexRoots_.IsEmpty() ? 0 : (hasCorners ? BakeMaterialCorners : 1);
    stage_.vertexStage = true;
    for (uint32 corner = 0; corner < stage_.cornerCount; ++corner) {
        batch_.corner = hasCorners ? corner : NoBakeMaterialCorner;
        ResetVertexComputed();
        for (const material::IrValueId root : vertexRoots_) {
            if (auto visited = Visit(root); !visited) {
                return visited;
            }
        }

        for (const material::IrValueId root : vertexRoots_) {
            const BakeMaterialSlot& source = slots_[root];
            const BakeMaterialSlot& target = cornerSlots_[corner * count + root];
            const usize words = evaluator::SlotWords(source);
            for (usize word = 0; word < words; ++word) {
                target.words[word] = source.words[word];
            }
        }
    }

    // 두 단계에 닿은 값은 픽셀 단계에서 다시 계산한다.
    stage_.vertexStage = false;
    batch_.corner = NoBakeMaterialCorner;
    ResetVertexComputed();
    return Result<void>::Success();
}

Result<void> BakeMaterialEvaluator::EvaluatePixelNormal() noexcept {
    namespace evaluator = bake_material_evaluator;
    if (normalRoot_ != material::NoIrValue) {
        if (auto visited = Visit(normalRoot_); !visited) {
            return visited;
        }
    }

    // 원문 EvaluateMaterialNormal: 결과(없으면 (0, 0, 1)) × TwoSidedSign(signedNormal일 때). 변환
    // 없이 pixelNormal에 둔다(StaticMeshVertexInput.rsh:310).
    if (options_.signedNormal) {
        if (auto supplied =
                inputs_->Extern(twoSidedSign_, Span<const BakeMaterialSlot>(), batch_, signSlot_);
            !supplied) {
            failedValue_ = evaluatorValue_;
            return supplied;
        }
    }

    for (uint32 lane = 0; lane < batch_.laneCount; ++lane) {
        uint32* normal = stage_.pixelNormal.Lane(lane);
        for (uint32 component = 0; component < evaluator::NormalComponents; ++component) {
            normal[component] = normalRoot_ != material::NoIrValue
                                    ? slots_[normalRoot_].Lane(lane)[component]
                                    : EvalBits(component == evaluator::NormalZ ? 1.0f : 0.0f);
        }

        if (!options_.signedNormal) {
            continue;
        }

        const float sign = EvalFloat(signSlot_.Lane(lane)[0]);
        for (uint32 component = 0; component < evaluator::NormalComponents; ++component) {
            normal[component] = EvalBits(EvalFloat(normal[component]) * sign);
        }
    }

    return Result<void>::Success();
}

Result<void> BakeMaterialEvaluator::EvaluateReflection() noexcept {
    namespace evaluator = bake_material_evaluator;
    if (auto supplied =
            inputs_->Extern(cameraVector_, Span<const BakeMaterialSlot>(), batch_, cameraSlot_);
        !supplied) {
        failedValue_ = evaluatorValue_;
        return supplied;
    }

    // −v + n × dot(n, v) × 2다(StaticMeshVertexInput.rsh VertexInputFinishMaterialInputs).
    for (uint32 lane = 0; lane < batch_.laneCount; ++lane) {
        const uint32* normal = stage_.pixelNormal.Lane(lane);
        const uint32* camera = cameraSlot_.Lane(lane);
        uint32* reflection = stage_.reflection.Lane(lane);
        float cosine = 0.0f;
        for (uint32 component = 0; component < evaluator::NormalComponents; ++component) {
            cosine += EvalFloat(normal[component]) * EvalFloat(camera[component]);
        }

        for (uint32 component = 0; component < evaluator::NormalComponents; ++component) {
            reflection[component] = EvalBits(EvalFloat(normal[component]) * cosine * 2.0f -
                                             EvalFloat(camera[component]));
        }
    }

    return Result<void>::Success();
}

Result<void> BakeMaterialEvaluator::CheckPending() noexcept {
    // 담는 칸이 Pending을 고르면 계약 위반이다. 번호가 가장 작은 Pending이 FailedValue다
    // (IGN033 detail 3 — 14.9.2절 IG4a2b "Pending").
    const usize pendingCount = pendings_.Size();
    const uint64 stored = batch_.resultLanes & bake_material_evaluator::LaneBits(batch_.laneCount);
    for (usize pending = 0; pending < pendingCount; ++pending) {
        for (const material::IrValueId root : roots_) {
            if ((pendingMasks_[root * pendingCount + pending] & stored) != 0) {
                failedValue_ = pendings_[pending];
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    return Result<void>::Success();
}

void BakeMaterialEvaluator::ResetVertexComputed() noexcept {
    for (const material::IrValueId id : vertexValues_) {
        computed_[id] = bake_material_evaluator::Unmarked;
    }
}

Result<void> BakeMaterialEvaluator::Visit(material::IrValueId root) noexcept {
    namespace evaluator = bake_material_evaluator;
    usize depth = 0;
    stack_[depth++] = Frame{root, evaluator::StageOperands};
    while (depth > 0) {
        Frame& top = stack_[depth - 1];
        const material::IrValueId id = top.id;
        if (computed_[id] == evaluator::Marked) {
            --depth;
            continue;
        }

        const material::IrValue& value = values_[id];
        const bool branch = value.op == evaluator::IrOp::Branch;
        if (top.stage == evaluator::StageOperands) {
            top.stage = evaluator::StageCompute;
            if (value.op == evaluator::IrOp::Interpolate) {
                // 피연산자는 정점 단계 값이다(꼭짓점 칸에서 보간한다 — 쌓지 않는다).
                continue;
            }

            if (constantLeaves_[id] != 0) {
                // 상수 블록에서 읽는다(피연산자를 평가하지 않는다).
                continue;
            }

            if (branch) {
                // Branch는 조건부터 계산하고 고른 쪽만 쌓는다(14.9.2절 "Branch").
                const material::IrValueId condition = value.operands[evaluator::BranchCondition];
                if (computed_[condition] == evaluator::Unmarked) {
                    stack_[depth++] = Frame{condition, evaluator::StageOperands};
                }

                continue;
            }

            for (uint32 at = value.operandCount; at > 0; --at) {
                const material::IrValueId operand = value.operands[at - 1];
                // 고르지 않은 쪽은 닿지 않은 값이라 칸이 없다.
                if (SkipsBakeOperand(choices_.View(), id, at - 1)) {
                    continue;
                }

                if (computed_[operand] == evaluator::Unmarked) {
                    stack_[depth++] = Frame{operand, evaluator::StageOperands};
                }
            }

            continue;
        }

        if (branch && top.stage == evaluator::StageCompute) {
            top.stage = evaluator::StageBranchSides;
            bool condition = false;
            const bool uniform =
                UniformCondition(value.operands[evaluator::BranchCondition], condition);
            const uint32 sides[] = {evaluator::BranchFalse, evaluator::BranchTrue};
            for (const uint32 side : sides) {
                const bool needed = !uniform || condition == (side == evaluator::BranchTrue);
                const material::IrValueId operand = value.operands[side];
                if (needed && computed_[operand] == evaluator::Unmarked) {
                    stack_[depth++] = Frame{operand, evaluator::StageOperands};
                }
            }

            continue;
        }

        if (auto computed = Compute(id); !computed) {
            if (failedValue_ == material::NoIrValue) {
                failedValue_ = id;
            }

            return computed;
        }

        computed_[id] = evaluator::Marked;
        --depth;
    }

    return Result<void>::Success();
}

Result<void> BakeMaterialEvaluator::Compute(material::IrValueId id) noexcept {
    if (constantLeaves_[id] != 0) {
        return ReadConstants(id);
    }

    const material::IrValue& value = values_[id];
    const BakeMaterialEvalFunction function = OperationEvalFunction(value.op);
    if (function == nullptr) {
        // 평가 함수가 없는 Custom 셋(상태 검사가 먼저 막는다 — IGN005),
        // 상수 블록을 거치지 않은 상수 프로그램 전용 셋(빌더 계약 위반)이다.
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    BakeMaterialEvalContext context;
    context.values = values_;
    context.slots = slots_.View();
    context.batch = &batch_;
    context.inputs = inputs_;
    context.stage = &stage_;
    if (auto evaluated = function(context, value, slots_[id]); !evaluated) {
        return evaluated;
    }

    if (!pendings_.IsEmpty()) {
        UpdatePendingMasks(id);
    }

    return Result<void>::Success();
}

Result<void> BakeMaterialEvaluator::ReadConstants(material::IrValueId id) noexcept {
    const Span<const float> floats = inputs_->Constants();
    const usize expected = static_cast<usize>(constants_.floatVectors) *
                           bake_material_evaluator::ConstantVectorComponents;
    if (floats.Size() != expected) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // Float는 멤버 하나, Double은 tile 멤버 다음 offset 멤버를 성분마다 (tile, offset)으로 엮는다.
    const uint32 parts = values_[id].type.scalar == material::IrScalar::Double ? 2 : 1;
    uint32* words = slots_[id].Lane(0);
    for (uint32 part = 0; part < parts; ++part) {
        const material::MaterialConstantMember& member =
            constants_.members[constantMembers_[id] + part];
        const usize first =
            static_cast<usize>(member.vector) * bake_material_evaluator::ConstantVectorComponents +
            member.firstComponent;
        for (uint32 component = 0; component < member.components; ++component) {
            words[component * parts + part] = EvalBits(floats[first + component]);
        }
    }

    return Result<void>::Success();
}

void BakeMaterialEvaluator::UpdatePendingMasks(material::IrValueId id) noexcept {
    namespace evaluator = bake_material_evaluator;
    const usize pendingCount = pendings_.Size();
    const material::IrValue& value = values_[id];
    uint64* masks = pendingMasks_.Data() + id * pendingCount;
    const auto operandMask = [&](material::IrValueId operand, usize pending) noexcept {
        return pendingMasks_[operand * pendingCount + pending];
    };

    // Pending 자신은 모든 칸이다.
    if (value.op == evaluator::IrOp::Pending) {
        for (usize pending = 0; pending < pendingCount; ++pending) {
            masks[pending] = pendings_[pending] == id ? AllBakeMaterialLanes : uint64{0};
        }

        return;
    }

    // PixelNormal과 그것으로 만든 ReflectionVector는 Normal 결과의 mask다(대표 노멀 단계 값).
    if (value.op == evaluator::IrOp::Extern && !stage_.vertexStage &&
        stage_.EvaluatorSlot(value.immediate[0]) != nullptr) {
        for (usize pending = 0; pending < pendingCount; ++pending) {
            masks[pending] =
                normalRoot_ != material::NoIrValue ? operandMask(normalRoot_, pending) : 0;
        }

        return;
    }

    // Select·Branch는 칸마다 고른 쪽의 mask와 조건 mask를 합친다(벡터 조건은 한 성분이라도 그 쪽을
    // 고르면 넣는다). 고르지 않은 쪽은 읽지 않는다(균일 Branch는 그 쪽을 계산하지 않았다).
    if (value.op == evaluator::IrOp::Select || value.op == evaluator::IrOp::Branch) {
        const material::IrValueId condition = value.operands[evaluator::BranchCondition];
        const material::IrValueId whenTrue = value.operands[evaluator::BranchTrue];
        const material::IrValueId whenFalse = value.operands[evaluator::BranchFalse];
        const BakeMaterialSlot& conditionSlot = slots_[condition];
        const uint32 components = values_[condition].type.components;
        for (usize pending = 0; pending < pendingCount; ++pending) {
            masks[pending] = operandMask(condition, pending);
        }

        for (uint32 lane = 0; lane < batch_.laneCount; ++lane) {
            const uint32* chosen = conditionSlot.Lane(lane);
            bool takesTrue = false;
            bool takesFalse = false;
            for (uint32 component = 0; component < components; ++component) {
                takesTrue = takesTrue || chosen[component] != 0;
                takesFalse = takesFalse || chosen[component] == 0;
            }

            const uint64 bit = uint64{1} << lane;
            for (usize pending = 0; pending < pendingCount; ++pending) {
                if (takesTrue) {
                    masks[pending] |= operandMask(whenTrue, pending) & bit;
                }

                if (takesFalse) {
                    masks[pending] |= operandMask(whenFalse, pending) & bit;
                }
            }
        }

        return;
    }

    // 나머지는 피연산자 mask의 합이다. Interpolate의 피연산자는 정점 단계 값이라 늘 0이다(정점
    // 닿음에는 Pending이 없다).
    for (usize pending = 0; pending < pendingCount; ++pending) {
        uint64 mask = 0;
        for (uint32 at = 0; at < value.operandCount; ++at) {
            mask |= operandMask(value.operands[at], pending);
        }

        masks[pending] = mask;
    }

    // 미분은 quad 네 칸을 읽는다(격자 묶음).
    const bool derivative = value.op == evaluator::IrOp::Ddx || value.op == evaluator::IrOp::Ddy;
    if (derivative && batch_.HasQuads()) {
        for (usize pending = 0; pending < pendingCount; ++pending) {
            masks[pending] = evaluator::ExpandToQuads(masks[pending]);
        }
    }
}

bool BakeMaterialEvaluator::UniformCondition(material::IrValueId condition,
                                             bool& value) const noexcept {
    const BakeMaterialSlot& slot = slots_[condition];
    value = slot.Lane(0)[0] != 0;
    if (!slot.wide) {
        return true;
    }

    for (uint32 lane = 1; lane < batch_.laneCount; ++lane) {
        if ((slot.Lane(lane)[0] != 0) != value) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::bake_material
