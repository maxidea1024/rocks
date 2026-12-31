#include "TextureNodeKernels.h"

// 노드 종류에서 계산으로 가는 분기다(Docs/Design/TextureGraph.ko.md 5장).
namespace rocks::texturegraph {

Result<void> RunTextureNode(const TextureNodeCall& call, TextureNodeResults results) noexcept {
    switch (call.op) {
    case TextureNodeOp::Texture:
    case TextureNodeOp::Material:
    case TextureNodeOp::MaterialFunction:
    case TextureNodeOp::Float:
    case TextureNodeOp::Color:
    case TextureNodeOp::Vector:
    case TextureNodeOp::InputImage:
    case TextureNodeOp::InputFloat:
    case TextureNodeOp::InputColor:
        return RunTextureInputNode(call, results[0]);
    case TextureNodeOp::Noise:
        return RunTextureNoiseNode(call, results[0]);
    case TextureNodeOp::Shape:
        return RunTextureShapeNode(call, results[0]);
    case TextureNodeOp::Gradient:
        return RunTextureGradientNode(call, results[0]);
    case TextureNodeOp::Checker:
        return RunTextureCheckerNode(call, results[0]);
    case TextureNodeOp::Bricks:
        return RunTextureBricksNode(call, results);
    case TextureNodeOp::TileSampler:
        return RunTextureTileSamplerNode(call, results);
    case TextureNodeOp::Cells:
        return RunTextureCellsNode(call, results);
    case TextureNodeOp::HistogramScan:
    case TextureNodeOp::AutoLevels:
    case TextureNodeOp::GradientMap:
    case TextureNodeOp::Posterize:
        return RunTextureToneNode(call, results[0]);
    case TextureNodeOp::NormalBlend:
        return RunTextureNormalBlendNode(call, results[0]);
    case TextureNodeOp::AmbientOcclusion:
        return RunTextureOcclusionNode(call, results[0]);
    case TextureNodeOp::Curvature:
        return RunTextureCurvatureNode(call, results[0]);
    case TextureNodeOp::Distance:
        return RunTextureDistanceNode(call, results[0]);
    case TextureNodeOp::SlopeBlur:
    case TextureNodeOp::DirectionalWarp:
    case TextureNodeOp::Swirl:
    case TextureNodeOp::Mirror:
    case TextureNodeOp::MakeSeamless:
        return RunTextureDistortNode(call, results[0]);
    case TextureNodeOp::Add:
    case TextureNodeOp::Subtract:
    case TextureNodeOp::Multiply:
    case TextureNodeOp::Divide:
    case TextureNodeOp::Minimum:
    case TextureNodeOp::Maximum:
    case TextureNodeOp::Power:
    case TextureNodeOp::Lerp:
    case TextureNodeOp::BrightnessContrast:
    case TextureNodeOp::HueSaturation:
    case TextureNodeOp::Levels:
    case TextureNodeOp::Invert:
    case TextureNodeOp::Grayscale:
    case TextureNodeOp::Threshold:
    case TextureNodeOp::SplitChannels:
    case TextureNodeOp::CombineChannels:
        return RunTextureColorNode(call, results);
    case TextureNodeOp::MultiplyAdd:
    case TextureNodeOp::Dot:
    case TextureNodeOp::Cross:
    case TextureNodeOp::IfThenElse:
    case TextureNodeOp::Absolute:
    case TextureNodeOp::Ceil:
    case TextureNodeOp::Floor:
    case TextureNodeOp::Round:
    case TextureNodeOp::Square:
    case TextureNodeOp::Cube:
    case TextureNodeOp::SquareRoot:
    case TextureNodeOp::CubeRoot:
    case TextureNodeOp::Exponential:
    case TextureNodeOp::Logarithm:
    case TextureNodeOp::Logarithm2:
    case TextureNodeOp::Logarithm10:
    case TextureNodeOp::Clamp:
    case TextureNodeOp::SmoothStep:
    case TextureNodeOp::Trigonometry:
    case TextureNodeOp::RgbToHsv:
    case TextureNodeOp::HsvToRgb:
    case TextureNodeOp::MaterialId:
        return RunTextureMathNode(call, results[0]);
    case TextureNodeOp::Blend:
        return RunTextureBlendNode(call, results[0]);
    case TextureNodeOp::Blur:
        return RunTextureBlurNode(call, results[0]);
    case TextureNodeOp::Warp:
        return RunTextureWarpNode(call, results[0]);
    case TextureNodeOp::NormalFromHeight:
        return RunTextureNormalNode(call, results[0]);
    case TextureNodeOp::EdgeDetect:
        return RunTextureEdgeNode(call, results[0]);
    case TextureNodeOp::Transform:
        return RunTextureTransformNode(call, results[0]);
    case TextureNodeOp::Graph:
    case TextureNodeOp::OutputSettings:
    case TextureNodeOp::Output:
        break;
    }

    return Result<void>::Failure(ErrorCode::Unsupported);
}

} // namespace rocks::texturegraph
