#include "LayeredSurfaceSource.h"

namespace rocks::material::detail {

namespace {

// 자식 마디의 이름이다(closure면 leaves[번호], 연산이면 node번호).
void AppendNode(StringBuilder<>& out, uint8 child) noexcept {
    if (child < IrLayeredFirstOperator) {
        out << "leaves[" << static_cast<uint32>(child) << "]";
    } else {
        out << "node" << static_cast<uint32>(child - IrLayeredFirstOperator);
    }
}

template <typename Function>
void ForEachClosure(uint8 closures, const Function& function) noexcept {
    for (uint32 index = 0; index < IrMaxLayeredClosures; ++index) {
        if ((closures & (1u << index)) != 0) {
            function(index);
        }
    }
}

} // namespace

void AppendLayeredSurfaceDefines(StringBuilder<>& out, const IrLayeredSurface& layered) noexcept {
    uint32 basisIndices = 0;
    for (uint32 index = 0; index < layered.closureCount; ++index) {
        basisIndices |= static_cast<uint32>(layered.basisOf[index]) << (index * 2);
    }

    // 연산이 없어도 배열 길이는 1이다(HLSL은 길이 0 배열을 받지 않는다).
    const uint32 operators = layered.operatorCount == 0 ? 1u : layered.operatorCount;
    const struct {
        StringView name;
        uint32 value;
        // 비트 묶음은 unsigned literal이다(셰이더가 자리를 민다).
        bool bits = false;
    } defines[] = {
        {"CLOSURES", layered.closureCount},
        {"WORDS", layered.words},
        {"COMPLEX", layered.complex ? 1u : 0u},
        {"BASES", layered.basisCount},
        {"BASIS_TANGENTS", layered.basisTangents, true},
        {"BASIS_INDICES", basisIndices, true},
        {"TOP_MASK", layered.topClosures, true},
        {"BOTTOM_MASK", layered.bottomClosures, true},
        {"GLINT", layered.glintClosures, true},
        {"SPECULAR_PROFILE", layered.specularProfileClosures, true},
        {"OPERATORS", operators},
        {"SHADING_MODELS", layered.shadingModels},
    };
    for (const auto& define : defines) {
        out << "#define MATERIAL_LAYERED_" << define.name << " " << define.value
            << (define.bits ? "u\n" : "\n");
    }
}

void AppendLayeredCombineFunction(StringBuilder<>& out, const IrLayeredSurface& layered) noexcept {
    out << "\nLayeredNode CombineMaterialLayeredClosures(LayeredMaterialClosures closures,\n"
           "                                           LayeredNode "
           "leaves[MATERIAL_LAYERED_CLOSURES],\n"
           "                                           inout LayeredPlacement "
           "placements[MATERIAL_LAYERED_CLOSURES]) {\n";
    for (uint32 index = 0; index < layered.operatorCount; ++index) {
        const IrLayeredOperator& item = layered.operators[index];
        out << "    const LayeredNode node" << index << " = ";
        switch (item.op) {
        case IrLayeredOp::HorizontalMix:
            out << "HorizontalNode(";
            break;
        case IrLayeredOp::VerticalLayer:
            out << "VerticalNode(";
            break;
        case IrLayeredOp::Add:
            out << "AddNode(";
            break;
        case IrLayeredOp::Weight:
            out << "WeightNode(";
            break;
        }

        AppendNode(out, item.left);
        if (item.op != IrLayeredOp::Weight) {
            out << ", ";
            AppendNode(out, item.right);
        }

        if (item.op == IrLayeredOp::HorizontalMix || item.op == IrLayeredOp::Weight) {
            out << ", closures.operands[" << index << "]";
        }

        out << ");\n";
        switch (item.op) {
        case IrLayeredOp::HorizontalMix:
            ForEachClosure(item.leftClosures, [&out, index](uint32 closure) noexcept {
                out << "    PlaceWeight(placements[" << closure
                    << "], 1.0 - saturate(closures.operands[" << index << "]));\n";
            });
            ForEachClosure(item.rightClosures, [&out, index](uint32 closure) noexcept {
                out << "    PlaceWeight(placements[" << closure << "], closures.operands[" << index
                    << "]);\n";
            });
            break;
        case IrLayeredOp::VerticalLayer:
            ForEachClosure(item.rightClosures, [&out, &item](uint32 closure) noexcept {
                out << "    PlaceBelow(placements[" << closure << "], ";
                AppendNode(out, item.left);
                out << ", true);\n";
            });
            break;
        case IrLayeredOp::Weight:
            ForEachClosure(item.leftClosures, [&out, index](uint32 closure) noexcept {
                out << "    PlaceWeight(placements[" << closure << "], closures.operands[" << index
                    << "]);\n";
            });
            break;
        case IrLayeredOp::Add:
            // 두 쪽 모두 제 무게를 그대로 갖는다.
            break;
        }
    }

    // 연산은 자식이 먼저 나오므로 마지막이 뿌리다.
    out << "    return ";
    AppendNode(out, layered.operatorCount == 0
                        ? uint8{0}
                        : static_cast<uint8>(IrLayeredFirstOperator + layered.operatorCount - 1));
    out << ";\n}\n";
}

} // namespace rocks::material::detail
