#include <Core/Containers/Array.h>
#include <MaterialCompiler/MaterialConstants.h>
#include <MaterialCompiler/MaterialIrLibrary.h>
#include <MaterialCompiler/MaterialResourceUse.h>
#include <MaterialSchema/MaterialContextValue.h>

// 자원 수 세기다(Docs/Design/MaterialEditor 14.5절 MED97). 규칙은 공개 헤더 주석을 따른다.
namespace rocks::material {

namespace {

// 값을 계산하는 셰이더 단계의 비트다.
constexpr uint8 UsedInVertex = 1;
constexpr uint8 UsedInPixel = 2;

// 장면의 버퍼를 읽는 문맥 값이다(UE AddEstimatedTextureSample을 부르는 함수들).
constexpr StringView LookupContextValues[] = {
    "SceneDepthAt",        "SceneColorAt",         "SceneDepthWithoutWaterAt",
    "SceneTextureLookup",  "DBufferTextureLookup", "PathTracingBufferTextureLookup",
    "NeuralTextureOutput", "NeuralBufferOutput"};

// 결과가 쓰이는 단계다. 이전 프레임 값이면 0이다.
uint8 ResourceUseStage(IrEntry entry) noexcept {
    switch (entry) {
    case IrEntry::Vertex:
    case IrEntry::CustomOutputVertex:
        return UsedInVertex;
    case IrEntry::VertexPrevious:
    case IrEntry::CustomOutputVertexPrevious:
        return 0;
    default:
        return UsedInPixel;
    }
}

bool ReadsSceneBuffer(const IrValue& value) noexcept {
    const Span<const MaterialContextValue> table = MaterialContextValues();
    if (value.immediate[0] >= table.Size()) {
        return false;
    }

    const StringView name = table[static_cast<usize>(value.immediate[0])].name;
    for (const StringView lookup : LookupContextValues) {
        if (name == lookup) {
            return true;
        }
    }

    return false;
}

// 텍스처를 읽는 값인가다.
bool IsTextureLookup(const IrValue& value) noexcept {
    switch (value.op) {
    case IrOp::TextureSample:
    case IrOp::SparseVolumePageTable:
    case IrOp::SparseVolumeTileData:
    case IrOp::VirtualTextureLoad:
    case IrOp::VirtualTextureSample:
        return true;
    case IrOp::Extern:
        return ReadsSceneBuffer(value);
    case IrOp::Library:
        return value.immediate[0] == static_cast<uint64>(IrLibraryFunction::Noise) &&
               IrLibraryNoiseReadsTextures(value.immediate[1]);
    default:
        return false;
    }
}

// 큰 좌표 연산이면 그 종류를 out에 쓰고 참이다. 값을 옮기거나 고르기만 하는 값은 연산이 아니다.
bool FindDoubleOperation(Span<const IrValue> values, const IrValue& value,
                         DoubleOperationKind& out) noexcept {
    const bool makesDouble = value.type.scalar == IrScalar::Double;
    bool readsDouble = false;
    usize matrices = 0;
    for (usize index = 0; index < value.operandCount; ++index) {
        const IrType& type = values[value.operands[index]].type;
        readsDouble = readsDouble || type.scalar == IrScalar::Double;
        matrices += type.IsMatrix() ? 1 : 0;
    }

    if (!makesDouble && !readsDouble) {
        return false;
    }

    switch (value.op) {
    case IrOp::Constant:
    case IrOp::Swizzle:
    case IrOp::Select:
    case IrOp::Branch:
    case IrOp::Extern:
    case IrOp::Interpolate:
    case IrOp::Parameter:
    case IrOp::CollectionValue:
    case IrOp::CustomArguments:
    case IrOp::CustomCall:
    case IrOp::CustomOutput:
        return false;
    case IrOp::Splat:
    case IrOp::Append:
        out = DoubleOperationKind::Constructor;
        return true;
    case IrOp::Convert:
        out = makesDouble ? DoubleOperationKind::Promote : DoubleOperationKind::Demote;
        return true;
    case IrOp::Add:
        out = DoubleOperationKind::Add;
        return true;
    case IrOp::Subtract:
    // 가상 텍스처의 UV는 세계 위치에서 볼륨의 원점을 뺀다.
    case IrOp::VirtualTextureUv:
        out = DoubleOperationKind::Subtract;
        return true;
    case IrOp::Divide:
        out = DoubleOperationKind::Divide;
        return true;
    case IrOp::Multiply:
        out = DoubleOperationKind::MultiplyVectorVector;
        return true;
    case IrOp::MatrixMultiply:
        out = matrices == 2 ? DoubleOperationKind::MultiplyMatrixMatrix
                            : DoubleOperationKind::MultiplyVectorMatrix;
        return true;
    default:
        out = DoubleOperationKind::Other;
        return true;
    }
}

} // namespace

Result<MaterialResourceUse> CountMaterialResourceUse(const IrModule& module,
                                                     Allocator& allocator) noexcept {
    const Span<const IrValue> values = module.Values();
    Array<uint8> stages(allocator);
    if (auto sized = stages.TryResize(values.Size()); !sized) {
        return Result<MaterialResourceUse>::Failure(sized.Error());
    }

    for (uint8& stage : stages) {
        stage = 0;
    }

    for (const IrResult& result : module.Results()) {
        stages[result.value] |= ResourceUseStage(result.entry);
    }

    MaterialResourceUse use;
    // 피연산자는 늘 앞 번호라 뒤에서부터 한 번이면 된다.
    for (usize next = values.Size(); next > 0; --next) {
        const usize index = next - 1;
        const IrValue& value = values[index];
        const uint8 used = stages[index];
        if (used == 0) {
            continue;
        }

        const uint8 needed = value.op == IrOp::Interpolate ? UsedInVertex : used;
        for (usize operand = 0; operand < value.operandCount; ++operand) {
            stages[value.operands[operand]] |= needed;
        }

        if (value.frequency <= IrFrequency::Uniform && IsMaterialConstantProgramOp(value.op)) {
            continue;
        }

        const bool isLookup = IsTextureLookup(value);
        DoubleOperationKind kind = DoubleOperationKind::Other;
        const bool isDouble = FindDoubleOperation(values, value, kind);
        const auto count = [&](MaterialStageUse& stage) noexcept {
            stage.textureLookups += isLookup ? 1u : 0u;
            stage.doubleOperations[static_cast<usize>(kind)] += isDouble ? 1u : 0u;
        };
        if ((used & UsedInVertex) != 0) {
            count(use.vertex);
        }

        if ((used & UsedInPixel) != 0) {
            count(use.pixel);
        }
    }

    return Result<MaterialResourceUse>::Success(use);
}

} // namespace rocks::material
