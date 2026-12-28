#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <MaterialCompiler/MaterialIrModule.h>
#include <MaterialSchema/MaterialTextureSampleFactor.h>

// IR 값의 성분이 메시 UV를 따라 어떻게 변하는지 따라간다(Docs/Design/TextureStreaming 5.7.6절 2)).
namespace rocks::material {

// 회전 표시가 없음이다.
inline constexpr uint32 NoUvRotation = 0;

// 메시 UV 채널의 최대 수다.
inline constexpr uint32 MaxUvChannels = 8;

// 파라미터 값 하나를 곱하거나 나눈다.
struct UvFactor {
    uint32 parameter = 0;
    uint8 component = 0;
    bool divides = false;

    friend bool operator==(const UvFactor&, const UvFactor&) noexcept = default;
};

// 값의 성분 하나다.
struct UvSlope {
    enum class State : uint8 {
        Unknown,
        // 픽셀 사이에 변하지 않지만 값은 모른다.
        Unchanging,
        // 픽셀 사이에 변하지 않고 u × 인수들이다.
        Product,
        // (u × U + v × V) × 인수들 + 변하지 않는 값이다. U와 V는 channel의 메시 UV다.
        Linear
    };

    State state = State::Unknown;
    uint8 channel = 0;
    uint8 factorCount = 0;
    // 회전한 결과면 몇 번째 성분인지다(0·1).
    uint8 rotatedSide = 0;
    // 회전한 결과면 그 회전의 번호다. u와 v는 돌리기 전의 것이다. 같은 번호의 두 성분이 함께 있을
    // 때만 두 행의 특이값이 맞다.
    uint32 rotation = NoUvRotation;
    double u = 0.0;
    double v = 0.0;
    // (parameter, component, divides) 순이다.
    UvFactor factors[MaxMaterialTextureSampleFactors];

    bool IsUnchanging() const noexcept {
        return state == State::Unchanging || state == State::Product;
    }
};

struct UvSlopes {
    UvSlope components[MaxIrComponents];
};

// 모듈의 모든 값을 정점 단계와 픽셀 단계로 한 번씩 따라간 결과다. 같은 값도 단계마다 뜻이 다르다:
// 픽셀의 TexCoord는 정점이 계산한 맞춤 UV를 보간한 것이다.
//
// 사용 예:
//   UvSlopeTable table(allocator);
//   if (auto built = table.Build(module); !built) { return built; }
//   const UvSlopes& coordinates = table.AtPixel(uv);
class UvSlopeTable {
public:
    explicit UvSlopeTable(Allocator& allocator) noexcept
        : vertex_(allocator), pixel_(allocator), rotations_(allocator) {
    }

    // 오류: 할당 실패.
    Result<void> Build(const IrModule& module) noexcept;

    const UvSlopes& AtPixel(IrValueId value) const noexcept {
        return pixel_[value];
    }

private:
    enum class Stage : uint8 {
        Vertex,
        Pixel
    };

    // 회전 번호가 같은지 가르는 값이다. 회전 하나나, 회전한 결과에 곱한 것 하나다.
    struct Rotation {
        bool scales = false;
        // 회전: 단계, 도는 방향, 돌리는 값과 각도의 번호와 성분이다.
        Stage stage = Stage::Vertex;
        bool mirrored = false;
        IrValueId rotated = NoIrValue;
        IrValueId angle = NoIrValue;
        uint8 angleComponent = 0;
        // 곱: 곱하기 전의 회전 번호와 곱한 값이다.
        uint32 parent = NoUvRotation;
        uint8 factorCount = 0;
        double coefficient = 0.0;
        UvFactor factors[MaxMaterialTextureSampleFactors];

        friend bool operator==(const Rotation&, const Rotation&) noexcept = default;
    };

    // 회전 행의 성분 하나다: sign × cos(각도) 또는 sign × sin(각도).
    struct Turn {
        IrValueId angle = NoIrValue;
        uint8 component = 0;
        bool cosine = false;
        bool negative = false;
    };

    const Array<UvSlopes>& Slopes(Stage stage) const noexcept {
        return stage == Stage::Vertex ? vertex_ : pixel_;
    }

    Result<UvSlopes> Follow(const IrValue& value, Stage stage) noexcept;
    // FollowsComponents인 실수 연산의 성분 하나다.
    Result<UvSlope> FollowComponent(const IrValue& value, uint8 component, Stage stage) noexcept;
    UvSlopes FollowExtern(const IrValue& value, Stage stage) const noexcept;
    Result<UvSlope> Dot(const IrValue& value, Stage stage) noexcept;
    // Dot(row, planar)가 planar를 돌린 결과의 한 성분이면 그 기울기, 아니면 모름이다.
    Result<UvSlope> Rotate(IrValueId row, IrValueId planar, Stage stage) noexcept;
    Result<UvSlope> Multiply(const UvSlope& left, const UvSlope& right) noexcept;
    // value의 성분이 변하지 않는 각도의 ±cos나 ±sin이면 out에 쓰고 참이다.
    bool FindTurn(IrValueId value, uint8 component, Stage stage, Turn& out) const noexcept;
    Result<uint32> FindOrAddRotation(const Rotation& rotation) noexcept;

    Span<const IrValue> values_;
    // 정점 결과 CustomizedUv<k>다(없으면 NoIrValue).
    IrValueId customizedUvs_[MaxUvChannels] = {};
    Array<UvSlopes> vertex_;
    Array<UvSlopes> pixel_;
    Array<Rotation> rotations_;
};

} // namespace rocks::material
