#include "TextureProgramBuilder.h"

#include "Nodes/TextureNodeSettings.h"

#include <Core/Move.h>
#include <Platform/Memory.h>

// 노드의 계산을 셰이더의 계산으로 옮긴다(Docs/Design/TextureGraph.ko.md 6.4절). 핀 값에서 셰이더의
// 값을 만드는 식은 CPU 계산(Nodes/*.cpp)과 같아야 한다.
namespace rocks::texturegraph {

namespace {

using platform::PlatformMath;
using Kernel = TextureShaderKernel;

uint32 WordOf(float value) noexcept {
    return platform::BitCast<uint32>(value);
}

// 차례로 채우는 words다.
class PassWords {
public:
    explicit PassWords(TextureGraphPass& pass) noexcept : words_(pass.words) {
    }

    PassWords& Integer(uint32 value) noexcept {
        words_[count_++] = value;
        return *this;
    }

    PassWords& Float(float value) noexcept {
        return Integer(WordOf(value));
    }

private:
    uint32* words_;
    usize count_ = 0;
};

// 핀 값이 필요 없는 계산이다. 없으면 Upload다.
Kernel PlainKernelOf(TextureNodeOp op) noexcept {
    switch (op) {
    case TextureNodeOp::Add:
        return Kernel::Add;
    case TextureNodeOp::Subtract:
        return Kernel::Subtract;
    case TextureNodeOp::Multiply:
        return Kernel::Multiply;
    case TextureNodeOp::Divide:
        return Kernel::Divide;
    case TextureNodeOp::Minimum:
        return Kernel::Minimum;
    case TextureNodeOp::Maximum:
        return Kernel::Maximum;
    case TextureNodeOp::Power:
        return Kernel::Power;
    case TextureNodeOp::Lerp:
        return Kernel::Lerp;
    case TextureNodeOp::MultiplyAdd:
        return Kernel::MultiplyAdd;
    case TextureNodeOp::Dot:
        return Kernel::Dot;
    case TextureNodeOp::Cross:
        return Kernel::Cross;
    case TextureNodeOp::Absolute:
        return Kernel::Absolute;
    case TextureNodeOp::Ceil:
        return Kernel::Ceil;
    case TextureNodeOp::Floor:
        return Kernel::Floor;
    case TextureNodeOp::Round:
        return Kernel::Round;
    case TextureNodeOp::Square:
        return Kernel::Square;
    case TextureNodeOp::Cube:
        return Kernel::Cube;
    case TextureNodeOp::SquareRoot:
        return Kernel::SquareRoot;
    case TextureNodeOp::CubeRoot:
        return Kernel::CubeRoot;
    case TextureNodeOp::Grayscale:
        return Kernel::Grayscale;
    case TextureNodeOp::RgbToHsv:
        return Kernel::RgbToHsv;
    case TextureNodeOp::HsvToRgb:
        return Kernel::HsvToRgb;
    case TextureNodeOp::CombineChannels:
        return Kernel::CombineChannels;
    default:
        return Kernel::Upload;
    }
}

// 핀 값을 읽는 수식과 조정이다. 이 묶음이 아니면 거짓이다.
bool DescribeColor(const TextureNodeCall& call, TextureGraphPass& pass) noexcept {
    PassWords words(pass);
    switch (call.op) {
    case TextureNodeOp::IfThenElse:
        pass.kernel = Kernel::IfThenElse;
        words.Integer(static_cast<uint32>(call.values[4].enumValue))
            .Integer(static_cast<uint32>(call.values[5].enumValue));
        return true;
    case TextureNodeOp::Exponential:
        pass.kernel = Kernel::Exponential;
        words.Float(MaxTextureExponent);
        return true;
    case TextureNodeOp::Logarithm:
        pass.kernel = Kernel::Logarithm;
        words.Float(1.0f);
        return true;
    case TextureNodeOp::Logarithm2:
        pass.kernel = Kernel::Logarithm;
        words.Float(NaturalToBase2);
        return true;
    case TextureNodeOp::Logarithm10:
        pass.kernel = Kernel::Logarithm;
        words.Float(NaturalToBase10);
        return true;
    case TextureNodeOp::Clamp:
        pass.kernel = Kernel::Clamp;
        words.Float(call.Float(1)).Float(math::Max(call.Float(2), call.Float(1)));
        return true;
    case TextureNodeOp::SmoothStep:
        pass.kernel = Kernel::SmoothStep;
        words.Float(call.Float(1)).Float(call.Float(2) - call.Float(1));
        return true;
    case TextureNodeOp::Trigonometry:
        pass.kernel = Kernel::Trigonometry;
        words.Integer(static_cast<uint32>(call.values[1].enumValue));
        return true;
    case TextureNodeOp::BrightnessContrast:
        pass.kernel = Kernel::ScaleOffset;
        words.Float(call.Float(2)).Float(0.5f - 0.5f * call.Float(2) + call.Float(1));
        return true;
    case TextureNodeOp::Invert:
        pass.kernel = Kernel::ScaleOffset;
        words.Float(-1.0f).Float(1.0f);
        return true;
    case TextureNodeOp::HueSaturation:
        pass.kernel = Kernel::HueSaturation;
        words.Float(call.Float(1) / 360.0f).Float(call.Float(2)).Float(call.Float(3));
        return true;
    case TextureNodeOp::Levels:
        pass.kernel = Kernel::Levels;
        words.Float(call.Float(1))
            .Float(call.Float(2) - call.Float(1))
            .Float(1.0f / math::Max(call.Float(3), math::KindaSmallNumber<float>))
            .Float(call.Float(4))
            .Float(call.Float(5) - call.Float(4));
        return true;
    case TextureNodeOp::Threshold:
        pass.kernel = Kernel::Threshold;
        words.Float(call.Float(1)).Float(call.Float(2));
        return true;
    case TextureNodeOp::HistogramScan: {
        const HistogramScanRange range = HistogramScanRangeOf(call);
        pass.kernel = Kernel::HistogramScan;
        words.Float(range.start).Float(range.width);
        return true;
    }
    case TextureNodeOp::GradientMap: {
        const float second = Saturate(call.Float(5));
        pass.kernel = Kernel::GradientMap;
        words.Float(second).Float(math::Max(Saturate(call.Float(6)), second));
        for (usize at = 0; at < TexturePassInputs; ++at) {
            pass.colors[at] = call.Color(1 + at);
        }

        return true;
    }
    case TextureNodeOp::Posterize:
        pass.kernel = Kernel::Posterize;
        words.Float(static_cast<float>(math::Max(call.Count(1), 2u)));
        return true;
    case TextureNodeOp::MaterialId: {
        const LinearColor fourth = call.Color(5);
        pass.kernel = Kernel::MaterialId;
        pass.colors[1] = call.Color(2);
        pass.colors[2] = call.Color(3);
        pass.colors[3] = call.Color(4);
        words.Integer(call.Count(1))
            .Float(math::Max(call.Float(6), 0.0f))
            .Integer(0)
            .Integer(0)
            .Float(fourth.r)
            .Float(fourth.g)
            .Float(fourth.b);
        return true;
    }
    case TextureNodeOp::Blend:
        pass.kernel = Kernel::Blend;
        words.Integer(static_cast<uint32>(call.values[3].enumValue)).Float(Saturate(call.Float(4)));
        return true;
    case TextureNodeOp::NormalBlend:
        pass.kernel = Kernel::NormalBlend;
        words.Float(call.Float(2));
        return true;
    default:
        return false;
    }
}

// 그림을 만드는 노드다. output은 결과의 번호다. 이 묶음이 아니면 거짓이다.
bool DescribeGenerator(const TextureNodeCall& call, usize output, TextureGraphPass& pass) noexcept {
    PassWords words(pass);
    switch (call.op) {
    case TextureNodeOp::Noise: {
        const NoiseSettings noise = NoiseSettingsOf(call);
        pass.kernel = Kernel::Noise;
        words.Integer(static_cast<uint32>(noise.kind))
            .Integer(noise.cellsX)
            .Integer(noise.cellsY)
            .Integer(noise.octaves)
            .Integer(noise.lacunarity)
            .Float(noise.persistence)
            .Integer(noise.seed);
        return true;
    }
    case TextureNodeOp::Shape: {
        const ShapeSettings shape = ShapeSettingsOf(call);
        pass.kernel = Kernel::Shape;
        words.Integer(static_cast<uint32>(shape.kind))
            .Integer(shape.sides)
            .Float(shape.softness)
            .Float(shape.thickness)
            .Float(shape.center.x)
            .Float(shape.center.y)
            .Float(shape.half.x)
            .Float(shape.half.y)
            .Float(shape.cosine)
            .Float(shape.sine);
        return true;
    }
    case TextureNodeOp::Gradient:
        pass.kernel = Kernel::Gradient;
        words.Integer(static_cast<uint32>(call.values[0].enumValue))
            .Integer(call.Count(2))
            .Float(call.Vector(1).x)
            .Float(call.Vector(1).y);
        return true;
    case TextureNodeOp::Checker:
        pass.kernel = Kernel::Checker;
        words.Integer(call.Count(0)).Integer(call.Count(1));
        pass.colors[0] = call.Color(2);
        pass.colors[1] = call.Color(3);
        return true;
    case TextureNodeOp::Bricks:
        pass.kernel = Kernel::Bricks;
        words.Integer(call.Count(0))
            .Integer(call.Count(1))
            .Integer(static_cast<uint32>(call.values[5].integer))
            .Integer(static_cast<uint32>(output))
            .Float(call.Float(2))
            .Float(call.Float(3) * 0.5f)
            .Float(math::Max(call.Float(4), 1.0f / static_cast<float>(call.width)))
            .Float(static_cast<float>(call.height) / static_cast<float>(call.width));
        return true;
    case TextureNodeOp::TileSampler: {
        constexpr uint32 OutputShift = 16;
        const TileSettings tiles = TileSettingsOf(call);
        pass.kernel = Kernel::Tiles;
        words.Integer(tiles.columns)
            .Integer(tiles.rows)
            .Integer(tiles.seed)
            .Integer(static_cast<uint32>(tiles.reach) | static_cast<uint32>(output) << OutputShift)
            .Float(tiles.scale)
            .Float(tiles.scaleRandom)
            .Float(tiles.rotation)
            .Float(tiles.rotationRandom)
            .Float(tiles.offsetRandom)
            .Float(tiles.valueRandom)
            .Float(tiles.rowOffset)
            .Float(tiles.cellAspect);
        return true;
    }
    case TextureNodeOp::Cells: {
        const CellSettings cells = CellSettingsOf(call);
        pass.kernel = Kernel::Cells;
        words.Integer(cells.columns)
            .Integer(cells.rows)
            .Integer(cells.seed)
            .Integer(static_cast<uint32>(output))
            .Float(cells.jitter);
        return true;
    }
    default:
        return false;
    }
}

// 이웃 화소를 읽는 노드다. 이 묶음이 아니면 거짓이다.
bool DescribeFilter(const TextureNodeCall& call, TextureGraphPass& pass) noexcept {
    const float texel = 1.0f / static_cast<float>(call.width);
    const float aspect = static_cast<float>(call.width) / static_cast<float>(call.height);
    PassWords words(pass);
    switch (call.op) {
    case TextureNodeOp::Warp:
        pass.kernel = Kernel::Warp;
        words.Float(call.Float(2));
        return true;
    case TextureNodeOp::DirectionalWarp: {
        const float angle = math::DegreesToRadians(call.Float(2));
        pass.kernel = Kernel::DirectionalWarp;
        words.Float(PlatformMath::Cos(angle) * call.Float(3))
            .Float(PlatformMath::Sin(angle) * call.Float(3) * aspect);
        return true;
    }
    case TextureNodeOp::Swirl:
        pass.kernel = Kernel::Swirl;
        words.Float(call.Vector(1).x)
            .Float(call.Vector(1).y)
            .Float(math::DegreesToRadians(call.Float(2)))
            .Float(math::Max(call.Float(3), math::KindaSmallNumber<float>))
            .Float(1.0f / aspect);
        return true;
    case TextureNodeOp::Transform: {
        const float angle = math::DegreesToRadians(call.Float(2));
        pass.kernel = Kernel::Transform;
        words.Float(call.Vector(1).x)
            .Float(call.Vector(1).y)
            .Float(PlatformMath::Cos(angle))
            .Float(PlatformMath::Sin(angle))
            .Float(call.Vector(3).x)
            .Float(call.Vector(3).y)
            .Integer(TransformSamplesOf(call.Vector(3)));
        return true;
    }
    case TextureNodeOp::Mirror: {
        const auto axis = call.Choice<TextureMirrorAxis>(1);
        pass.kernel = Kernel::Mirror;
        words.Integer(axis != TextureMirrorAxis::Vertical ? 1 : 0)
            .Integer(axis != TextureMirrorAxis::Horizontal ? 1 : 0);
        return true;
    }
    case TextureNodeOp::MakeSeamless:
        pass.kernel = Kernel::MakeSeamless;
        words.Float(math::Max(call.Float(1), texel));
        return true;
    case TextureNodeOp::SlopeBlur: {
        const float reach = math::Max(SlopeBlurReach, texel);
        const uint32 samples = math::Min(call.Count(3), MaxSlopeBlurSamples);
        pass.kernel = Kernel::SlopeBlur;
        words.Float(reach)
            .Float(reach * aspect)
            .Float(call.Float(2) / static_cast<float>(samples))
            .Float(aspect)
            .Integer(samples);
        return true;
    }
    case TextureNodeOp::Blur: {
        // Gaussian은 여러 걸음이라 AddBlur가 만든다.
        const bool radial = call.Choice<TextureBlurKind>(2) == TextureBlurKind::Radial;
        const float radius = math::Max(call.Float(1), 0.0f);
        const float angle = math::DegreesToRadians(call.Float(3));
        pass.kernel = Kernel::LineBlur;
        words.Float(radial ? call.Vector(4).x : PlatformMath::Cos(angle) * radius)
            .Float(radial ? call.Vector(4).y : PlatformMath::Sin(angle) * radius * aspect)
            .Float(radius * 2.0f)
            .Integer(radial ? 1 : 0);
        return true;
    }
    case TextureNodeOp::EdgeDetect:
    case TextureNodeOp::Curvature: {
        const float reach = math::Max(call.Float(1), texel);
        pass.kernel = call.op == TextureNodeOp::EdgeDetect ? Kernel::EdgeDetect : Kernel::Curvature;
        words.Float(reach).Float(reach * aspect).Float(call.Float(2));
        return true;
    }
    case TextureNodeOp::NormalFromHeight:
        pass.kernel = Kernel::Normal;
        words.Float(call.Float(1) * NormalHeightScale * static_cast<float>(call.width) * 0.5f)
            .Float(call.Choice<TextureNormalFormat>(2) == TextureNormalFormat::OpenGl ? 1.0f
                                                                                      : -1.0f);
        return true;
    case TextureNodeOp::AmbientOcclusion:
        pass.kernel = Kernel::Occlusion;
        words.Float(math::Max(call.Float(1), texel))
            .Float(call.Float(2))
            .Float(call.Float(3))
            .Float(aspect);
        return true;
    default:
        return false;
    }
}

bool MakesItsOwnImage(TextureNodeOp op) noexcept {
    switch (op) {
    case TextureNodeOp::Texture:
    case TextureNodeOp::Material:
    case TextureNodeOp::MaterialFunction:
    case TextureNodeOp::Noise:
    case TextureNodeOp::Shape:
    case TextureNodeOp::Gradient:
    case TextureNodeOp::Checker:
    case TextureNodeOp::Bricks:
    case TextureNodeOp::TileSampler:
    case TextureNodeOp::Cells:
        return true;
    default:
        return false;
    }
}

} // namespace

bool TextureProgramBuilder::KeepsConstantImage(TextureNodeOp op) noexcept {
    return op == TextureNodeOp::Warp || op == TextureNodeOp::DirectionalWarp ||
           op == TextureNodeOp::SlopeBlur;
}

bool TextureProgramBuilder::IsConstantResult(const TextureNodeCall& call) noexcept {
    if (MakesItsOwnImage(call.op)) {
        return false;
    }

    if (KeepsConstantImage(call.op)) {
        return call.images[0]->IsConstant();
    }

    for (const TextureImage* image : call.images) {
        if (image != nullptr && !image->IsConstant()) {
            return false;
        }
    }

    return true;
}

Result<usize> TextureProgramBuilder::Push(const TextureGraphPass& pass) noexcept {
    auto added = program_.passes.TryPushBack(pass);
    return added ? Result<usize>::Success(program_.passes.Size() - 1)
                 : Result<usize>::Failure(added.Error());
}

Result<usize> TextureProgramBuilder::AddImage(TextureImage&& image) noexcept {
    TextureGraphPass pass;
    pass.width = image.Width();
    pass.height = image.Height();
    pass.image = program_.images.Size();
    if (auto added = program_.images.TryPushBack(Move(image)); !added) {
        return Result<usize>::Failure(added.Error());
    }

    return Push(pass);
}

Result<usize> TextureProgramBuilder::AddBlur(const TextureNodeCall& call,
                                             TextureGraphPass pass) noexcept {
    const float radius = BoxBlurRadiusOf(call);
    usize source = pass.inputs[0];
    for (uint32 step = 0; step < BoxBlurPasses * 2; ++step) {
        const bool down = step >= BoxBlurPasses;
        const BoxBlurKernel box(down ? call.height : call.width, radius);
        const uint32 taps = static_cast<uint32>(box.whole) * 2 + 1;
        // 읽는 수(묶음 크기 + 묶음 수)가 가장 적은 크기다.
        const auto block = static_cast<uint32>(
            math::Max(PlatformMath::Floor(PlatformMath::Sqrt(static_cast<float>(taps))), 1.0f));
        TextureGraphPass blocks = pass;
        blocks.kernel = Kernel::BoxBlocks;
        blocks.inputs[0] = source;
        PassWords(blocks).Integer(down ? 1 : 0).Integer(block);
        auto grouped = Push(blocks);
        if (!grouped) {
            return grouped;
        }

        TextureGraphPass sum = pass;
        sum.kernel = Kernel::BoxSum;
        sum.inputs[0] = grouped.Value();
        sum.inputs[1] = source;
        PassWords(sum)
            .Integer(down ? 1 : 0)
            .Integer(block)
            .Integer(taps / block)
            .Integer(taps % block)
            .Integer(static_cast<uint32>(box.Behind(0, box.whole)))
            .Float(box.fraction)
            .Float(static_cast<float>(box.scale));
        auto blurred = Push(sum);
        if (!blurred) {
            return blurred;
        }

        source = blurred.Value();
    }

    return Result<usize>::Success(source);
}

Result<usize> TextureProgramBuilder::AddDistance(const TextureNodeCall& call,
                                                 TextureGraphPass pass) noexcept {
    pass.kernel = Kernel::Seed;
    PassWords(pass).Float(call.Float(1));
    auto found = Push(pass);
    if (!found) {
        return found;
    }

    // 이 거리보다 먼 곳은 어차피 검정이다. 반복하는 그림이라 가장 먼 거리도 반 변이다.
    const float reach = DistanceReachOf(call);
    const uint32 longest = math::Max(math::Max(call.width, call.height) / 2, 1u);
    uint32 jump = 1;
    while (jump < longest && static_cast<float>(jump) < reach) {
        jump *= 2;
    }

    bool refined = false;
    // 거리 1을 한 번 더 돌면 드물게 남는 한 화소 오차가 거의 사라진다.
    for (bool finished = false; !finished; jump = math::Max(jump / 2, 1u)) {
        finished = refined;
        refined = jump == 1;
        TextureGraphPass flood = pass;
        flood.kernel = Kernel::Flood;
        flood.inputs[0] = found.Value();
        PassWords(flood).Integer(jump);
        found = Push(flood);
        if (!found) {
            return found;
        }
    }

    pass.kernel = Kernel::Distance;
    pass.inputs[0] = found.Value();
    PassWords(pass).Float(reach);
    return Push(pass);
}

Result<usize> TextureProgramBuilder::AddAutoLevels(TextureGraphPass pass) noexcept {
    usize source = pass.inputs[0];
    TextureGraphPass range = pass;
    range.kernel = Kernel::Range;
    bool first = true;
    while (first || range.width > 1 || range.height > 1) {
        PassWords(range).Integer(range.width).Integer(range.height).Integer(first ? 1 : 0);
        range.width = (range.width + TextureRangeBlock - 1) / TextureRangeBlock;
        range.height = (range.height + TextureRangeBlock - 1) / TextureRangeBlock;
        range.inputs[0] = source;
        auto gathered = Push(range);
        if (!gathered) {
            return gathered;
        }

        source = gathered.Value();
        first = false;
    }

    pass.kernel = Kernel::StretchRange;
    pass.inputs[1] = source;
    return Push(pass);
}

Result<void> TextureProgramBuilder::Add(const TextureNodeCall& call,
                                        const usize (&sources)[MaxTextureNodeInputs],
                                        usize (&results)[MaxTextureNodeOutputs]) noexcept {
    TextureGraphPass pass;
    pass.width = call.width;
    pass.height = call.height;
    // 노드의 Image 핀은 모두 앞에 있고 네 개까지다.
    for (usize at = 0; at < TexturePassInputs; ++at) {
        if (call.images[at] == nullptr) {
            continue;
        }

        pass.inputs[at] = sources[at];
        if (sources[at] == IndexNone) {
            pass.colors[at] = call.images[at]->At(0, 0);
        }
    }

    if (call.op == TextureNodeOp::SplitChannels) {
        for (usize at = 0; at < MaxTextureNodeOutputs; ++at) {
            pass.kernel = Kernel::SplitChannel;
            PassWords(pass).Integer(static_cast<uint32>(at));
            auto added = Push(pass);
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            results[at] = added.Value();
        }

        return Result<void>::Success();
    }

    if (DescribeGenerator(call, 0, pass)) {
        for (usize at = 0; at < TextureOutputCountOf(call.op); ++at) {
            (void)DescribeGenerator(call, at, pass);
            auto added = Push(pass);
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            results[at] = added.Value();
        }

        return Result<void>::Success();
    }

    auto added = Result<usize>::Failure(ErrorCode::Unsupported);
    pass.kernel = PlainKernelOf(call.op);
    if (pass.kernel != Kernel::Upload) {
        added = Push(pass);
    } else if (call.op == TextureNodeOp::Blur &&
               call.Choice<TextureBlurKind>(2) == TextureBlurKind::Gaussian) {
        added = AddBlur(call, pass);
    } else if (call.op == TextureNodeOp::Distance) {
        added = AddDistance(call, pass);
    } else if (call.op == TextureNodeOp::AutoLevels) {
        added = AddAutoLevels(pass);
    } else if (DescribeColor(call, pass) || DescribeFilter(call, pass)) {
        added = Push(pass);
    }

    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    results[0] = added.Value();
    return Result<void>::Success();
}

Result<void> TextureProgramBuilder::Finish(usize result) noexcept {
    Array<TextureGraphPass>& passes = program_.passes;
    // 옮긴 뒤의 색인이다. 쓰지 않으면 IndexNone이다.
    Array<usize> moved(passes.GetAllocator());
    if (auto sized = moved.TryResize(result + 1); !sized) {
        return sized;
    }

    for (usize& index : moved) {
        index = IndexNone;
    }

    moved[result] = result;
    for (usize at = result + 1; at > 0; --at) {
        if (moved[at - 1] == IndexNone) {
            continue;
        }

        for (const usize input : passes[at - 1].inputs) {
            if (input != IndexNone) {
                moved[input] = input;
            }
        }
    }

    usize count = 0;
    for (usize at = 0; at <= result; ++at) {
        if (moved[at] == IndexNone) {
            continue;
        }

        TextureGraphPass pass = passes[at];
        for (usize& input : pass.inputs) {
            input = input == IndexNone ? IndexNone : moved[input];
        }

        passes[count] = pass;
        moved[at] = count;
        ++count;
    }

    while (passes.Size() > count) {
        (void)passes.TryPopBack();
    }

    return Result<void>::Success();
}

} // namespace rocks::texturegraph
