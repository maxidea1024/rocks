#include "SurfaceBudget.h"

#include <Base/InitializerList.h>

#include "SurfaceRecord.h"
#include "Translator.h"

// 표면 예산 루프다(Docs/Design/MaterialSystem 6.11절 LS-G3). 단계와 byte 셈은 UE
// SubstrateTranslatorCommon.cpp(STC)의 줄 번호를 따른다.
namespace rocks::material::detail {

namespace {

// 편 노드의 연산이다(UE SUBSTRATE_OPERATOR_*).
enum class BudgetOp : uint8 {
    Bsdf,
    Horizontal,
    Vertical,
    Add,
    Weight,
    Select
};

// 편 노드의 BSDF 종류다(UE SUBSTRATE_BSDF_TYPE_* — 연산은 UE 기본값 SLAB).
enum class BudgetBsdf : uint8 {
    Slab,
    Unlit,
    Hair,
    Eye,
    SingleLayerWater,
    VolumetricFogCloud,
    Toon
};

// 편 노드 수 상한이다(한도 검사가 연산 수 15를 지켰다 — 편 노드는 버리지 않는 연산이다).
constexpr uint32 BudgetMaxNodes = SurfaceMaxOperatorCount;
constexpr int32 NoBudgetNode = -1;
// byte 셈 단위다(UE UintByteSize·SUBSTRATE_PACKED_SHAREDLOCALBASIS_STRIDE_BYTES —
// SubstrateDefinitions.h:27).
constexpr uint32 UintBytes = sizeof(uint32);
constexpr uint32 SharedLocalBasisStrideBytes = 4;
// Blendable 고정 closure 수다(UE GetClosurePerPixel — RenderUtils.cpp:2330).
constexpr uint32 BlendableClosuresPerPixel = 1;
// 결과 uint 수의 포화 값이다(UE uint8 SubstrateUintPerPixel).
constexpr uint32 MaxUintPerPixel = 255;
// 단순화 순서 키에서 층 깊이 자리다(UE FOperatorToSimplify — Index 16 bit, Depth 16 bit).
constexpr uint32 OrderDepthShift = 16;

struct BudgetNode {
    BudgetOp op = BudgetOp::Bsdf;
    BudgetBsdf bsdf = BudgetBsdf::Slab;
    uint16 features = 0;
    // parameter blending을 요청하는가(사용자 속성·Select·Decal·단순화 단계).
    bool request = false;
    // 아래 트리에 Weight가 있는가(쓰는 것은 펴지 않은 사용자 blending 기록뿐이다 — 편 아래 Weight는
    // 그 노드로 센다).
    bool weightBelow = false;
    int32 left = NoBudgetNode;
    int32 right = NoBudgetNode;
    // 회마다 정하는 값이다(UE bUseParameterBlending·bRootOfParameterBlendingSubTree·OperatorType
    // BSDF 전환·bIsTop·bIsBottom).
    bool use = false;
    bool root = false;
    bool converted = false;
    bool isTop = false;
    bool isBottom = false;

    bool Discarded() const noexcept {
        return use && !root;
    }

    bool IsBsdf() const noexcept {
        return op == BudgetOp::Bsdf || converted;
    }
};

struct BudgetTree {
    BudgetNode nodes[BudgetMaxNodes];
    uint32 count = 0;
};

// 잎 기록의 BSDF 종류다.
BudgetBsdf LeafBsdf(const SurfaceRecord& record) noexcept {
    switch (record.kind) {
    case SurfaceKind::Unlit:
        return BudgetBsdf::Unlit;
    case SurfaceKind::VolumetricFogCloud:
        return BudgetBsdf::VolumetricFogCloud;
    case SurfaceKind::Hair:
        return BudgetBsdf::Hair;
    case SurfaceKind::Eye:
        return BudgetBsdf::Eye;
    case SurfaceKind::SingleLayerWater:
        return BudgetBsdf::SingleLayerWater;
    case SurfaceKind::Toon:
        return BudgetBsdf::Toon;
    case SurfaceKind::Classic:
        // static shading model 하나면 그 전용 BSDF, 그 밖은 slab 최악 경우다(UE MES:632–773).
        if (record.budgetFlow == SurfaceFlowBit(SurfaceFlow::Unlit)) {
            return BudgetBsdf::Unlit;
        }

        if (record.budgetFlow == SurfaceFlowBit(SurfaceFlow::Hair)) {
            return BudgetBsdf::Hair;
        }

        if (record.budgetFlow == SurfaceFlowBit(SurfaceFlow::Eye)) {
            return BudgetBsdf::Eye;
        }

        if (record.budgetFlow == SurfaceFlowBit(SurfaceFlow::SingleLayerWater)) {
            return BudgetBsdf::SingleLayerWater;
        }

        return BudgetBsdf::Slab;
    default:
        return BudgetBsdf::Slab;
    }
}

BudgetOp OperatorOf(SurfaceOperator op) noexcept {
    switch (op) {
    case SurfaceOperator::HorizontalMix:
        return BudgetOp::Horizontal;
    case SurfaceOperator::VerticalLayer:
        return BudgetOp::Vertical;
    case SurfaceOperator::Add:
        return BudgetOp::Add;
    case SurfaceOperator::Weight:
        return BudgetOp::Weight;
    case SurfaceOperator::Select:
        return BudgetOp::Select;
    }

    return BudgetOp::Add;
}

// 뿌리 기록을 경로마다 전위 순서로 편다(UE 경로마다 등록 — 번호 = 등록 순서). 사용자 blending
// 기록은 펴지 않는다(아래는 늘 버려진다).
Result<void> Expand(const Translator& translator, IrValueId root, BudgetTree& tree) noexcept {
    struct Pending {
        IrValueId value;
        int32 parent;
        bool right;
    };

    Pending stack[BudgetMaxNodes * 2];
    uint32 depth = 0;
    tree.count = 0;
    if (translator.FindSurface(root) == nullptr) {
        // 표면 기록이 없으면 UE 기본 BSDF(기능 없는 slab)다(STC SubstrateGetDefaultBSDFOperator).
        tree.nodes[0] = BudgetNode();
        tree.count = 1;
        return Result<void>::Success();
    }

    stack[depth++] = Pending{root, NoBudgetNode, false};
    while (depth > 0) {
        const Pending pending = stack[--depth];
        if (tree.count >= BudgetMaxNodes) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        const int32 index = static_cast<int32>(tree.count++);
        BudgetNode& node = tree.nodes[index];
        node = BudgetNode();
        if (pending.parent != NoBudgetNode) {
            BudgetNode& parent = tree.nodes[pending.parent];
            (pending.right ? parent.right : parent.left) = index;
        }

        const SurfaceRecord* record = translator.FindSurface(pending.value);
        if (record == nullptr) {
            continue;
        }

        node.features = record->features;
        if (record->kind == SurfaceKind::Decal) {
            // UE ConvertToDecal은 늘 blending인 Weight 연산이다(MES:2014–2031).
            node.op = BudgetOp::Weight;
            node.request = true;
            node.weightBelow = record->weightBelow;
            continue;
        }

        if (record->kind != SurfaceKind::Operator) {
            node.bsdf = LeafBsdf(*record);
            continue;
        }

        node.op = OperatorOf(record->op);
        node.request = record->parameterBlending;
        node.weightBelow = record->weightBelow;
        if (node.request) {
            continue;
        }

        // 왼쪽(첫 자식)을 먼저 펴도록 오른쪽부터 쌓는다.
        for (usize side = 2; side > 0; --side) {
            const IrValueId child = record->children[side - 1];
            if (child == NoIrValue) {
                continue;
            }

            if (depth >= BudgetMaxNodes * 2) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }

            stack[depth++] = Pending{child, index, side == 2};
        }
    }

    return Result<void>::Success();
}

// 단순화 순서다(UE STC:629–681 — Horizontal·Vertical·Add를 (층 깊이, 번호)로).
struct SimplifyOrder {
    uint32 keys[BudgetMaxNodes];
    int32 nodes[BudgetMaxNodes];
    uint32 count = 0;
};

void CollectOrder(const BudgetTree& tree, int32 index, uint32 bottom,
                  SimplifyOrder& order) noexcept {
    const BudgetNode& node = tree.nodes[index];
    const uint32 layerDepth = bottom;
    if (node.op == BudgetOp::Vertical) {
        if (node.left != NoBudgetNode) {
            CollectOrder(tree, node.left, bottom, order);
        }

        if (node.right != NoBudgetNode) {
            CollectOrder(tree, node.right, bottom + 1, order);
        }
    } else {
        if (node.left != NoBudgetNode) {
            CollectOrder(tree, node.left, bottom, order);
        }

        if (node.right != NoBudgetNode) {
            CollectOrder(tree, node.right, bottom, order);
        }
    }

    if (node.op == BudgetOp::Vertical || node.op == BudgetOp::Horizontal ||
        node.op == BudgetOp::Add) {
        order.keys[order.count] = (layerDepth << OrderDepthShift) | static_cast<uint32>(index);
        order.nodes[order.count] = index;
        ++order.count;
    }
}

// 1. blending 표지를 내려보내고 뿌리를 BSDF로 바꾼다(UE STC:750–811). 버려지지 않은 BSDF 수를
// closures에 더한다.
void Mark(BudgetTree& tree, int32 index, bool inside, uint32& closures) noexcept {
    BudgetNode& node = tree.nodes[index];
    const bool request = node.request;
    const bool root = request && !inside;
    const bool use = request || inside;
    // UE는 Slab·Unlit·Hair·Eye·Toon 종류만 표지를 받는다(연산은 기본 종류 SLAB).
    const bool takes = node.op != BudgetOp::Bsdf || node.bsdf == BudgetBsdf::Slab ||
                       node.bsdf == BudgetBsdf::Unlit || node.bsdf == BudgetBsdf::Hair ||
                       node.bsdf == BudgetBsdf::Eye || node.bsdf == BudgetBsdf::Toon;
    node.use = takes && use;
    node.root = takes && root;
    node.converted = false;
    if (node.left != NoBudgetNode) {
        Mark(tree, node.left, use, closures);
    }

    if (node.right != NoBudgetNode) {
        Mark(tree, node.right, use, closures);
    }

    if (node.op == BudgetOp::Bsdf) {
        closures += inside ? 0u : 1u;
        return;
    }

    if (root) {
        node.converted = true;
        ++closures;
    }
}

// 2. 위·아래 층이다(UE STC:908–1008 — Vertical 왼쪽 = 위, 오른쪽 = 아래).
void Layers(BudgetTree& tree, int32 index, uint32 top, uint32 bottom) noexcept {
    BudgetNode& node = tree.nodes[index];
    if (node.IsBsdf()) {
        const uint32 vertical = top + bottom;
        node.isTop = vertical == 0 || top == vertical;
        node.isBottom = vertical == 0 || bottom == vertical;
        return;
    }

    const bool layered = node.op == BudgetOp::Vertical;
    if (node.left != NoBudgetNode) {
        Layers(tree, node.left, top + (layered ? 1u : 0u), bottom);
    }

    if (node.right != NoBudgetNode) {
        Layers(tree, node.right, top, bottom + (layered ? 1u : 0u));
    }
}

struct PassResult {
    uint32 bytes = 0;
    uint32 closures = 0;
    uint16 features = 0;
    SurfaceComplexity complexity = SurfaceComplexity::Simple;
};

// 3·4. 분류와 byte다(UE STC:1010–1310). Blendable 저장은 글린트를 담지 못하므로(F0·F90에 굽는다)
// 특수 복합으로 세지 않는다.
PassResult Count(const BudgetTree& tree, uint32 effectiveClosures, bool blendable) noexcept {
    PassResult result;
    bool simple = effectiveClosures == 1;
    bool single = effectiveClosures == 1;
    bool custom = false;
    bool fastWater = false;
    bool coverageBelowOne = false;
    bool special = false;
    for (uint32 index = 0; index < tree.count; ++index) {
        const BudgetNode& node = tree.nodes[index];
        if ((node.Discarded() && node.op == BudgetOp::Weight) ||
            (node.request && node.weightBelow)) {
            coverageBelowOne = true;
        }

        if (node.Discarded()) {
            continue;
        }

        if (!node.IsBsdf()) {
            if (node.op == BudgetOp::Weight) {
                simple = false;
                single = false;
            }

            continue;
        }

        const bool colored = !node.isTop;
        result.features = static_cast<uint16>(result.features | node.features);
        switch (node.bsdf) {
        case BudgetBsdf::Slab:
            if (!blendable && (node.features & SurfaceComplexSpecialFeatureMask) != 0) {
                special = true;
                simple = false;
                single = false;
            }

            simple = simple && !colored && (node.features & SurfaceComplexFeatureMask) == 0 &&
                     (node.features & SurfaceSingleFeatureMask) == 0;
            single = single && !colored && (node.features & SurfaceComplexFeatureMask) == 0;
            break;
        case BudgetBsdf::Hair:
        case BudgetBsdf::Eye:
        case BudgetBsdf::Toon:
            simple = false;
            single = false;
            custom = true;
            break;
        case BudgetBsdf::SingleLayerWater:
            simple = false;
            single = false;
            fastWater = true;
            break;
        case BudgetBsdf::Unlit:
        case BudgetBsdf::VolumetricFogCloud:
            break;
        }
    }

    single = single && !simple;
    if (coverageBelowOne) {
        simple = false;
        single = false;
    }

    if (!simple && !single && !custom && !fastWater) {
        // 머리와 공유 기저(closure마다 하나 — UE UsedSharedLocalBasesCount).
        result.bytes += UintBytes + effectiveClosures * SharedLocalBasisStrideBytes;
    }

    for (uint32 index = 0; index < tree.count; ++index) {
        const BudgetNode& node = tree.nodes[index];
        if (node.Discarded() || !node.IsBsdf()) {
            continue;
        }

        ++result.closures;
        const bool colored = !node.isTop;
        // UE 순서다(STC:1166–1206): simple → single → 전용 부호화 → 물 빠른 길 → 색 무게.
        if (simple) {
            result.bytes += 2 * UintBytes;
            continue;
        }

        if (single || custom) {
            result.bytes += UintBytes;
        } else if (fastWater) {
            result.bytes += 2 * UintBytes;
            continue;
        } else if (colored) {
            // BSDF 상태·색 무게·빛 투과 무게다.
            result.bytes += 3 * UintBytes;
        } else {
            result.bytes += UintBytes;
        }

        const uint16 features = node.features;
        const auto has = [features](SurfaceFeature feature) noexcept {
            return (features & SurfaceFeatureBit(feature)) != 0;
        };

        switch (node.bsdf) {
        case BudgetBsdf::Slab: {
            result.bytes += 2 * UintBytes;
            if (blendable) {
                // Blendable은 기능 byte를 세지 않는다(내보내기가 낮춘다 — STC:1219–1224).
                break;
            }

            // 산란 셰이딩 모델을 위층에 놓으면 그 MFP로 얇은 부피가 된다. UE는 연결된 MFP 핀만 세어
            // 이 단어를 빠뜨린다(이름 붙인 차이 — LayeredSurface 8.9절).
            const bool simpleVolume =
                !node.isBottom && (has(SurfaceFeature::MfpPluggedIn) || has(SurfaceFeature::Sss));
            const bool subsurface = node.isBottom && has(SurfaceFeature::Sss);
            if (has(SurfaceFeature::EdgeColor) ||
                has(SurfaceFeature::SecondRoughnessOrSimpleClearCoat)) {
                result.bytes += UintBytes;
            }

            if (subsurface || simpleVolume) {
                result.bytes += UintBytes;
            }

            if (has(SurfaceFeature::Fuzz)) {
                result.bytes += UintBytes;
            }

            if (has(SurfaceFeature::SpecularProfile)) {
                result.bytes += UintBytes;
            }

            if (has(SurfaceFeature::Glint)) {
                // UV 24 bit 둘과 비율 16 bit, 화면 미분 half 넷이다.
                result.bytes += 4 * UintBytes;
            }

            if (has(SurfaceFeature::Eye)) {
                result.bytes += 2 * UintBytes;
            }

            if (has(SurfaceFeature::Hair)) {
                result.bytes += 2 * UintBytes;
            }

            break;
        }

        case BudgetBsdf::Hair:
        case BudgetBsdf::Eye:
        case BudgetBsdf::Toon:
            // 전용 부호화다. UE Toon은 복합 배치에 든다(ToonShading TOD2 차이).
            result.bytes += 2 * UintBytes;
            break;
        case BudgetBsdf::SingleLayerWater:
        case BudgetBsdf::Unlit:
        case BudgetBsdf::VolumetricFogCloud:
            // 물은 빠른 길에서 끝났고 Unlit은 저장하지 않는다.
            break;
        }
    }

    result.complexity = simple    ? SurfaceComplexity::Simple
                        : single  ? SurfaceComplexity::Single
                        : special ? SurfaceComplexity::ComplexSpecial
                                  : SurfaceComplexity::Complex;
    return result;
}

uint32 PopCount(uint32 value) noexcept {
    uint32 count = 0;
    for (; value != 0; value &= value - 1) {
        ++count;
    }

    return count;
}

// 종류다(UE STC:1357–1414 — 순서가 의미다).
SurfaceMaterialType MaterialTypeOf(MaterialDomain domain, uint32 closures, uint16 flow) noexcept {
    switch (domain) {
    case MaterialDomain::LightFunction:
        return SurfaceMaterialType::LightFunction;
    case MaterialDomain::PostProcess:
        return SurfaceMaterialType::PostProcess;
    case MaterialDomain::UserInterface:
        return SurfaceMaterialType::UserInterface;
    case MaterialDomain::DeferredDecal:
        return SurfaceMaterialType::Decal;
    case MaterialDomain::Surface:
    case MaterialDomain::Volume:
        break;
    }

    if (closures > 1) {
        return SurfaceMaterialType::MultipleSlabs;
    }

    const uint16 multiple =
        static_cast<uint16>(SurfaceFlowBit(SurfaceFlow::Slab) | SurfaceFlowBit(SurfaceFlow::Hair) |
                            SurfaceFlowBit(SurfaceFlow::Eye) | SurfaceFlowBit(SurfaceFlow::Toon));
    if (PopCount(flow & multiple) > 1) {
        return SurfaceMaterialType::MultipleBsdfs;
    }

    const struct {
        SurfaceFlow flow;
        SurfaceMaterialType type;
    } singles[] = {
        {SurfaceFlow::Unlit, SurfaceMaterialType::Unlit},
        {SurfaceFlow::VolumetricFogCloud, SurfaceMaterialType::VolumetricFogCloud},
        {SurfaceFlow::Hair, SurfaceMaterialType::Hair},
        {SurfaceFlow::Eye, SurfaceMaterialType::Eye},
        {SurfaceFlow::SingleLayerWater, SurfaceMaterialType::SingleLayerWater},
        {SurfaceFlow::Toon, SurfaceMaterialType::Toon},
    };
    for (const auto& entry : singles) {
        if ((flow & SurfaceFlowBit(entry.flow)) != 0) {
            return entry.type;
        }
    }

    return SurfaceMaterialType::SingleSlab;
}

// 잎 종류의 흐르는 비트다(UE bHas* — 회마다 BSDF를 만나며 켠다).
uint16 LeafFlows(const BudgetTree& tree) noexcept {
    uint16 flow = 0;
    for (uint32 index = 0; index < tree.count; ++index) {
        const BudgetNode& node = tree.nodes[index];
        if (node.op != BudgetOp::Bsdf) {
            continue;
        }

        switch (node.bsdf) {
        case BudgetBsdf::Slab:
            flow = static_cast<uint16>(flow | SurfaceFlowBit(SurfaceFlow::Slab));
            break;
        case BudgetBsdf::Unlit:
            flow = static_cast<uint16>(flow | SurfaceFlowBit(SurfaceFlow::Unlit));
            break;
        case BudgetBsdf::Hair:
            flow = static_cast<uint16>(flow | SurfaceFlowBit(SurfaceFlow::Hair));
            break;
        case BudgetBsdf::Eye:
            flow = static_cast<uint16>(flow | SurfaceFlowBit(SurfaceFlow::Eye));
            break;
        case BudgetBsdf::SingleLayerWater:
            flow = static_cast<uint16>(flow | SurfaceFlowBit(SurfaceFlow::SingleLayerWater));
            break;
        case BudgetBsdf::VolumetricFogCloud:
            flow = static_cast<uint16>(flow | SurfaceFlowBit(SurfaceFlow::VolumetricFogCloud));
            break;
        case BudgetBsdf::Toon:
            flow = static_cast<uint16>(flow | SurfaceFlowBit(SurfaceFlow::Toon));
            break;
        }
    }

    return flow;
}

// 마지막 회의 트리를 내보내기 계획으로 옮긴다. 편 순서가 전위라 아래 마디는 바로 뒤에 이어진다.
uint8 WritePlan(const BudgetTree& tree, int32 index, SurfaceClosurePlan& plan) noexcept {
    const BudgetNode& node = tree.nodes[index];
    uint32 below = 0;
    for (const int32 child : {node.left, node.right}) {
        if (child != NoBudgetNode) {
            below += 1u + WritePlan(tree, child, plan);
        }
    }

    SurfacePlanNode& out = plan.nodes[index];
    out.closure = node.IsBsdf() && !node.Discarded();
    out.top = node.isTop;
    out.bottom = node.isBottom;
    out.features = node.features;
    out.descendants = static_cast<uint8>(below);
    return out.descendants;
}

} // namespace

Result<SurfaceBudgetStatus> AnalyzeSurfaceBudget(const Translator& translator, IrValueId root,
                                                 const MaterialTranslationTarget& target,
                                                 MaterialDomain domain, MaterialSurfaceLayout& out,
                                                 SurfaceClosurePlan& plan) noexcept {
    BudgetTree tree;
    if (auto expanded = Expand(translator, root, tree); !expanded) {
        return Result<SurfaceBudgetStatus>::Failure(expanded.Error());
    }

    // 예산이다(UE GetBytePerPixel·GetClosurePerPixel — Blendable은 20 byte·closure 1).
    const bool blendable = target.surfaceStorage == MaterialSurfaceStorage::Blendable;
    uint32 budgetBytes = SurfaceMinBytesPerPixel;
    uint32 budgetClosures = BlendableClosuresPerPixel;
    if (!blendable) {
        const uint32 rounded =
            target.surfaceBytesPerPixel > SurfaceMaxBytesPerPixel
                ? SurfaceMaxBytesPerPixel
                : (target.surfaceBytesPerPixel + UintBytes - 1) / UintBytes * UintBytes;
        budgetBytes = rounded < SurfaceMinBytesPerPixel ? SurfaceMinBytesPerPixel : rounded;
        const uint32 closures = target.surfaceClosuresPerPixel;
        budgetClosures = closures < 1                            ? 1u
                         : closures > SurfaceMaxClosuresPerPixel ? SurfaceMaxClosuresPerPixel
                                                                 : closures;
    }

    SimplifyOrder order;
    CollectOrder(tree, 0, 0, order);
    // 오름차순으로 두고 뒤(가장 깊은 층, 큰 번호)부터 뺀다(UE Sort·Top·Pop).
    for (uint32 at = 1; at < order.count; ++at) {
        for (uint32 back = at; back > 0 && order.keys[back - 1] > order.keys[back]; --back) {
            const uint32 key = order.keys[back];
            const int32 node = order.nodes[back];
            order.keys[back] = order.keys[back - 1];
            order.nodes[back] = order.nodes[back - 1];
            order.keys[back - 1] = key;
            order.nodes[back - 1] = node;
        }
    }

    // UE 검증 MaterialType(MTV_*)과 회마다 만난 BSDF 종류의 합이다(STC:735–811 — budgetFlow).
    const SurfaceRecord* rootRecord = translator.FindSurface(root);
    const uint16 flow = static_cast<uint16>(
        LeafFlows(tree) |
        (rootRecord != nullptr ? rootRecord->budgetFlow : SurfaceFlowBit(SurfaceFlow::Slab)));
    bool first = true;
    // 접을 연산이 없으면(slab 하나) 곧바로 기능을 끄는 단계로 간다(이름 붙인
    // 차이 — UE는 오류로 끝낸다).
    bool full = order.count == 0;
    bool slabSimplified = false;
    bool fits = false;
    bool simplified = false;
    do {
        if (!first && !full && !fits && order.count > 0) {
            // 가장 깊은 연산에 blending을 켠다(STC:695–704).
            tree.nodes[order.nodes[order.count - 1]].request = true;
            --order.count;
            full = full || order.count == 0;
        } else if (!first && full && !fits && order.count == 0 && !slabSimplified) {
            // 모든 기능을 끈다(STC:705–714).
            for (uint32 index = 0; index < tree.count; ++index) {
                tree.nodes[index].features = 0;
            }

            slabSimplified = true;
        } else if (first) {
            first = false;
        } else {
            return Result<SurfaceBudgetStatus>::Success(SurfaceBudgetStatus::UnknownStatus);
        }

        uint32 closures = 0;
        Mark(tree, 0, false, closures);
        Layers(tree, 0, 0, 0);
        const PassResult pass = Count(tree, closures, blendable);
        fits = pass.bytes <= budgetBytes && pass.closures <= budgetClosures;
        if (!fits && full && slabSimplified) {
            return Result<SurfaceBudgetStatus>::Success(SurfaceBudgetStatus::CannotSimplify);
        }

        // 회마다 결과를 쓴다(STC:1336–1418 — 마지막 회가 남는다).
        simplified = simplified || !fits;
        const uint32 uints = (pass.bytes + UintBytes - 1) / UintBytes;
        out.materialType = MaterialTypeOf(domain, closures, flow);
        out.complexity = pass.complexity;
        out.closureCount = static_cast<uint8>(closures);
        out.uintPerPixel = static_cast<uint8>(uints > MaxUintPerPixel ? MaxUintPerPixel : uints);
        out.features = pass.features;
        out.simplified = simplified;
    } while (!fits);

    plan = SurfaceClosurePlan();
    plan.count = tree.count;
    (void)WritePlan(tree, 0, plan);
    return Result<SurfaceBudgetStatus>::Success(SurfaceBudgetStatus::Fits);
}

} // namespace rocks::material::detail
