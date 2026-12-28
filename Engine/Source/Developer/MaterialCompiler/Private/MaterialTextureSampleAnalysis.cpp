#include <MaterialCompiler/MaterialTextureSampleAnalysis.h>

#include "MaterialUvSlope.h"

#include <Core/Math/MathUtility.h>
#include <DeterministicMath/DeterministicMath.h>
#include <MaterialCompiler/MaterialIrTextureSample.h>
#include <MaterialSchema/MaterialContextValue.h>

namespace rocks::material {

namespace {

// 표본이 텍스처를 읽는 mip을 화면의 UV 변화로 정하는지 가르는 문맥 값이다. 둘은 관찰 지점의
// 설정이고, 텍스처 스트리밍이 관찰 지점에서 따로 센다(5.7.4절).
constexpr StringView ViewMipBias = "MaterialTextureMipBias";
constexpr StringView ViewDerivativeMultiply = "MaterialTextureDerivativeMultiply";

// 텍스처 slot 하나를 읽는 값 하나다.
struct TextureRead {
    uint32 texture = 0;
    bool measured = false;
    uint8 channel = 0;
    // 좌표의 각 행이다.
    UvSlope rows[MaterialTextureSampleRows];
};

class TextureSampleFinder {
public:
    TextureSampleFinder(Allocator& allocator, const IrModule& module) noexcept
        : module_(module), values_(module.Values()), slopes_(allocator), fixedMips_(allocator),
          reads_(allocator) {
    }

    Result<void> Run(Array<MaterialTextureSample>& samples,
                     Array<MaterialTextureSampleFactor>& factors) noexcept {
        if (auto built = slopes_.Build(module_); !built) {
            return built;
        }

        if (auto marked = MarkFixedMips(); !marked) {
            return marked;
        }

        if (auto read = FindReads(); !read) {
            return read;
        }

        for (uint32 slot = 0; slot < module_.Textures().Size(); ++slot) {
            if (auto written = WriteSlot(slot, samples, factors); !written) {
                return written;
            }
        }

        return Result<void>::Success();
    }

private:
    // 화면의 UV 변화로 mip을 고르지 않는 값이다: 정점 단계에서 계산하거나 변위에 쓴다. 변위는
    // Polyte가 맞춤 UV를 계산한 뒤의 채널로 기울기를 따로 만든다.
    Result<void> MarkFixedMips() noexcept {
        if (auto sized = fixedMips_.TryResize(values_.Size()); !sized) {
            return sized;
        }

        for (const IrResult& result : module_.Results()) {
            switch (result.entry) {
            case IrEntry::Vertex:
            case IrEntry::VertexPrevious:
            case IrEntry::CustomOutputVertex:
            case IrEntry::CustomOutputVertexPrevious:
            case IrEntry::Displacement:
                fixedMips_[result.value] = true;
                break;
            default:
                break;
            }
        }

        // 피연산자는 늘 앞 번호다. 보간 값의 피연산자는 정점 단계에서 계산한다.
        for (usize index = values_.Size(); index-- > 0;) {
            const IrValue& value = values_[index];
            if (!fixedMips_[index] && value.op != IrOp::Interpolate) {
                continue;
            }

            for (uint8 operand = 0; operand < value.operandCount; ++operand) {
                fixedMips_[value.operands[operand]] = true;
            }
        }

        return Result<void>::Success();
    }

    Result<void> FindReads() noexcept {
        for (usize index = 0; index < values_.Size(); ++index) {
            const IrValue& value = values_[index];
            // 크기는 내용이 아니다. sparse volume texture는 상주를 따로 관리한다.
            if (value.op == IrOp::TextureSize || value.op == IrOp::ResidentTextureMip) {
                continue;
            }

            for (uint8 operand = 0; operand < value.operandCount; ++operand) {
                const IrValue& texture = values_[value.operands[operand]];
                if (!texture.type.IsTexture() ||
                    texture.type.texture == IrTextureKind::SparseVolumeTexture) {
                    continue;
                }

                if (texture.op != IrOp::Texture ||
                    texture.immediate[3] >= module_.Textures().Size()) {
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                TextureRead read;
                read.texture = static_cast<uint32>(texture.immediate[3]);
                read.measured = value.op == IrOp::TextureSample && !fixedMips_[index] &&
                                Measure(value, texture.type.texture, read);
                if (auto added = reads_.TryPushBack(read); !added) {
                    return added;
                }
            }
        }

        return Result<void>::Success();
    }

    // 표본의 좌표가 메시 UV를 따라 변하는 빠르기를 read에 쓴다. 알 수 없으면 거짓이다.
    bool Measure(const IrValue& sample, IrTextureKind kind, TextureRead& read) const noexcept {
        uint8 rows = 0;
        switch (kind) {
        case IrTextureKind::Texture2D:
        case IrTextureKind::External:
        case IrTextureKind::Texture2DArray:
            rows = 2;
            break;
        case IrTextureKind::Texture3D:
            rows = 3;
            break;
        default:
            // 큐브의 좌표는 방향이다.
            return false;
        }

        // gather는 첫 mip을, decal 표본은 물체의 경계에서 따로 고른 mip을 읽는다.
        if (sample.immediate[3] != 0) {
            return false;
        }

        IrValueId coordinates = sample.operands[1];
        double scale = 1.0;
        switch (static_cast<IrTextureMipMode>(sample.immediate[1])) {
        case IrTextureMipMode::Implicit:
            break;
        case IrTextureMipMode::Bias: {
            double bias = 0.0;
            if (!FindBias(sample.operands[2], bias)) {
                return false;
            }

            scale = deterministic::Exp2(bias);
            break;
        }

        case IrTextureMipMode::Gradient: {
            const IrValue& ddx = values_[WithoutViewMultiply(sample.operands[2])];
            const IrValue& ddy = values_[WithoutViewMultiply(sample.operands[3])];
            if (ddx.op != IrOp::Ddx || ddy.op != IrOp::Ddy || ddx.operands[0] != ddy.operands[0]) {
                return false;
            }

            coordinates = ddx.operands[0];
            break;
        }

        default:
            return false;
        }

        return ReadRows(slopes_.AtPixel(coordinates), rows, scale, read);
    }

    static bool ReadRows(const UvSlopes& slopes, uint8 rows, double scale,
                         TextureRead& read) noexcept {
        bool varies = false;
        for (uint8 row = 0; row < rows; ++row) {
            const UvSlope& slope = slopes.components[row];
            if (slope.IsUnchanging()) {
                continue;
            }

            if (slope.state != UvSlope::State::Linear ||
                (varies && slope.channel != read.channel)) {
                return false;
            }

            varies = true;
            read.channel = slope.channel;
            read.rows[row] = slope;
            read.rows[row].u *= scale;
            read.rows[row].v *= scale;
            if (!math::IsFinite(static_cast<float>(read.rows[row].u)) ||
                !math::IsFinite(static_cast<float>(read.rows[row].v))) {
                return false;
            }
        }

        // 돌린 값은 회전의 두 결과가 하나씩 함께 있어야 돌리기 전의 값과 특이값이 같다.
        for (uint8 row = 0; row < rows; ++row) {
            if (read.rows[row].rotation == NoUvRotation) {
                continue;
            }

            uint32 sides[2] = {};
            for (uint8 other = 0; other < rows; ++other) {
                if (read.rows[other].rotation == read.rows[row].rotation) {
                    ++sides[read.rows[other].rotatedSide];
                }
            }

            if (sides[0] != 1 || sides[1] != 1) {
                return false;
            }
        }

        return varies;
    }

    bool IsContextValue(IrValueId value, StringView name) const noexcept {
        const IrValue& context = values_[value];
        const Span<const MaterialContextValue> table = MaterialContextValues();
        return context.op == IrOp::Extern && context.immediate[0] < table.Size() &&
               table[static_cast<usize>(context.immediate[0])].name == name;
    }

    // mip bias에서 관찰 지점의 몫을 뺀 나머지다. 상수가 아니면 거짓이다.
    bool FindBias(IrValueId value, double& out) const noexcept {
        if (IsContextValue(value, ViewMipBias)) {
            out = 0.0;
            return true;
        }

        const IrValue& sum = values_[value];
        if (sum.op == IrOp::Add) {
            if (IsContextValue(sum.operands[1], ViewMipBias)) {
                value = sum.operands[0];
            } else if (IsContextValue(sum.operands[0], ViewMipBias)) {
                value = sum.operands[1];
            }
        }

        // 상주 mip에 맞추는 연산은 화면 미분을 쓰는 셰이더의 bias를 바꾸지 않는다.
        if (values_[value].op == IrOp::ResidentTextureMip) {
            value = values_[value].operands[2];
        }

        const UvSlope& bias = slopes_.AtPixel(value).components[0];
        out = bias.u;
        return bias.state == UvSlope::State::Product && bias.factorCount == 0;
    }

    // 명시 미분에서 관찰 지점의 배율을 벗긴 값이다.
    IrValueId WithoutViewMultiply(IrValueId value) const noexcept {
        const IrValue& product = values_[value];
        if (product.op != IrOp::Multiply) {
            return value;
        }

        for (uint8 operand = 0; operand < 2; ++operand) {
            const IrValueId factor = product.operands[operand];
            const IrValue& splat = values_[factor];
            if (splat.op == IrOp::Splat &&
                IsContextValue(splat.operands[0], ViewDerivativeMultiply)) {
                return product.operands[1 - operand];
            }
        }

        return value;
    }

    static bool SameRead(const TextureRead& left, const TextureRead& right) noexcept {
        if (left.channel != right.channel) {
            return false;
        }

        for (uint32 row = 0; row < MaterialTextureSampleRows; ++row) {
            const UvSlope& a = left.rows[row];
            const UvSlope& b = right.rows[row];
            if (static_cast<float>(a.u) != static_cast<float>(b.u) ||
                static_cast<float>(a.v) != static_cast<float>(b.v) ||
                a.factorCount != b.factorCount) {
                return false;
            }

            for (uint8 index = 0; index < a.factorCount; ++index) {
                if (!(a.factors[index] == b.factors[index])) {
                    return false;
                }
            }
        }

        return true;
    }

    // slot 하나의 항목을 쓴다. 하나라도 재지 못했으면 모든 mip이 필요하므로 그것만 쓴다.
    Result<void> WriteSlot(uint32 slot, Array<MaterialTextureSample>& samples,
                           Array<MaterialTextureSampleFactor>& factors) noexcept {
        MaterialTextureSample sample;
        sample.texture = slot;
        sample.kind = MaterialTextureSampleKind::NotSampled;
        for (const TextureRead& read : reads_) {
            if (read.texture != slot) {
                continue;
            }

            sample.kind = read.measured ? MaterialTextureSampleKind::Measured
                                        : MaterialTextureSampleKind::Unmeasured;
            if (!read.measured) {
                break;
            }
        }

        if (sample.kind != MaterialTextureSampleKind::Measured) {
            return samples.TryPushBack(sample);
        }

        for (usize index = 0; index < reads_.Size(); ++index) {
            const TextureRead& read = reads_[index];
            if (read.texture != slot || WasWritten(index)) {
                continue;
            }

            sample.uvChannel = read.channel;
            sample.firstFactor = static_cast<uint32>(factors.Size());
            for (uint8 row = 0; row < MaterialTextureSampleRows; ++row) {
                const UvSlope& slope = read.rows[row];
                sample.slopes[row * 2] = static_cast<float>(slope.u);
                sample.slopes[row * 2 + 1] = static_cast<float>(slope.v);
                for (uint8 at = 0; at < slope.factorCount; ++at) {
                    MaterialTextureSampleFactor factor;
                    factor.parameter = slope.factors[at].parameter;
                    factor.component = slope.factors[at].component;
                    factor.row = row;
                    factor.divides = slope.factors[at].divides;
                    if (auto added = factors.TryPushBack(factor); !added) {
                        return added;
                    }
                }
            }

            sample.factorCount = static_cast<uint32>(factors.Size()) - sample.firstFactor;
            if (auto added = samples.TryPushBack(sample); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    // 같은 slot을 같은 방식으로 읽는 앞의 값이 있는가다.
    bool WasWritten(usize index) const noexcept {
        for (usize earlier = 0; earlier < index; ++earlier) {
            if (reads_[earlier].texture == reads_[index].texture &&
                SameRead(reads_[earlier], reads_[index])) {
                return true;
            }
        }

        return false;
    }

    const IrModule& module_;
    Span<const IrValue> values_;
    UvSlopeTable slopes_;
    // 값마다 화면의 UV 변화로 mip을 고르지 않는지다.
    Array<bool> fixedMips_;
    // 값 번호 순이다.
    Array<TextureRead> reads_;
};

} // namespace

Result<void> FindMaterialTextureSamples(const IrModule& module,
                                        Array<MaterialTextureSample>& samples,
                                        Array<MaterialTextureSampleFactor>& factors) noexcept {
    samples.Clear();
    factors.Clear();
    TextureSampleFinder finder(samples.GetAllocator(), module);
    auto found = finder.Run(samples, factors);
    if (!found) {
        samples.Clear();
        factors.Clear();
    }

    return found;
}

} // namespace rocks::material
