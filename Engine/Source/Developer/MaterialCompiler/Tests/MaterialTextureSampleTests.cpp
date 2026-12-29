#include "MaterialSampleGraph.h"

#include <Base/InitializerList.h>
#include <MaterialCompiler/MaterialIrTextureSample.h>

// 머티리얼의 텍스처 배율 시험이다(Docs/Design/TextureStreaming 5.7.6절 2)·3)): 좌표의 식마다 배율이
// 맞는지, 알 수 없는 좌표와 mip 방식을 재지 않음으로 두는지 본다.
using namespace rocks;
using namespace rocks::material;
namespace material_texture_sample_tests_file {

using namespace material_sample_graph;

namespace {

IrTextureSampleDesc Mips(IrTextureMipMode mode) noexcept {
    IrTextureSampleDesc desc;
    desc.mipMode = mode;
    return desc;
}

} // namespace

// 배율은 좌표 행렬의 작은 특이값이다. 성분마다 따로 본 빠르기가 아니다.
TEST(MaterialTextureSample_ScaleIsTheSmallestSingularValue) {
    {
        SampleGraph graph;
        CHECK(Near(graph.Scale(graph.Uv()), 1.0));
        REQUIRE(graph.samples.Size() == 1 && graph.factors.IsEmpty());
        CHECK(graph.samples[0].uvChannel == 0);
    }

    {
        SampleGraph graph;
        CHECK(
            Near(graph.Scale(graph.Binary(IrOp::Multiply, graph.Uv(3), graph.Float({4.0f, 4.0f}))),
                 4.0));
        REQUIRE(graph.samples.Size() == 1);
        CHECK(graph.samples[0].uvChannel == 3);
    }

    {
        // 두 축의 배율이 다르면 느린 쪽이다.
        SampleGraph graph;
        CHECK(
            Near(graph.Scale(graph.Binary(IrOp::Multiply, graph.Uv(), graph.Float({-8.0f, 0.25f}))),
                 0.25));
    }

    {
        // (U, U + 0.1V)의 두 행은 길이가 모두 1쯤이다.
        SampleGraph graph;
        const IrValueId u = graph.Pick(graph.Uv(), {0});
        const IrValueId v =
            graph.Binary(IrOp::Multiply, graph.Pick(graph.Uv(), {1}), graph.Float({0.1f}));
        CHECK(Near(graph.Scale(graph.Append(u, graph.Binary(IrOp::Add, u, v))), 0.0706225));
    }

    {
        SampleGraph graph;
        const IrValueId swapped =
            graph.Binary(IrOp::Multiply, graph.Pick(graph.Uv(), {1, 0}), graph.Float({0.9f, 0.9f}));
        CHECK(Near(graph.Scale(graph.Binary(IrOp::Add, graph.Uv(), swapped)), 0.1));
    }

    {
        // (U + V, U − V)다. 빼는 쪽의 부호가 틀리면 0이 된다.
        SampleGraph graph;
        const IrValueId u = graph.Pick(graph.Uv(), {0});
        const IrValueId v = graph.Pick(graph.Uv(), {1});
        CHECK(Near(graph.Scale(graph.Append(graph.Binary(IrOp::Add, u, v),
                                            graph.Binary(IrOp::Subtract, u, v))),
                   1.4142135));
    }

    {
        // 한 방향으로만 변한다. 식은 알지만 필요한 크기를 정할 수 없다.
        SampleGraph graph;
        CHECK(graph.Scale(graph.Pick(graph.Uv(), {0, 0})) == 0.0);
        CHECK(graph.samples[0].kind == MaterialTextureSampleKind::Measured);
    }

    {
        SampleGraph graph;
        CHECK(graph.Scale(graph.Append(graph.Pick(graph.Uv(), {0}), graph.Float({0.5f}))) == 0.0);
    }

    {
        // 메시 UV를 따라 변하지 않는 좌표다. UV 채널이 없다.
        SampleGraph graph;
        CHECK(graph.Scale(graph.Float({0.5f, 0.5f})) == Unmeasured);
    }
}

// 변하지 않는 값을 더하는 것은 배율을 바꾸지 않는다. 곱하는 값은 상수나 파라미터여야 한다.
TEST(MaterialTextureSample_FollowsArithmetic) {
    {
        SampleGraph graph;
        const IrValueId offset = graph.Splat(graph.Unary(IrOp::Sin, graph.Time()));
        CHECK(Near(graph.Scale(graph.Binary(
                       IrOp::Subtract, offset,
                       graph.Binary(IrOp::Multiply, graph.Uv(), graph.Float({2.0f, 2.0f})))),
                   2.0));
    }

    {
        SampleGraph graph;
        CHECK(graph.Scale(graph.Binary(IrOp::Multiply, graph.Uv(), graph.Splat(graph.Time()))) ==
              Unmeasured);
    }

    {
        SampleGraph graph;
        CHECK(graph.Scale(graph.Binary(IrOp::Multiply, graph.Uv(), graph.Uv())) == Unmeasured);
    }

    {
        // 모르는 값은 어느 쪽에 더해도 모른다.
        SampleGraph graph;
        CHECK(graph.Scale(graph.Binary(IrOp::Add, graph.Uv(),
                                       graph.Unary(IrOp::Saturate, graph.Uv()))) == Unmeasured);
    }

    {
        SampleGraph graph;
        CHECK(graph.Scale(graph.Binary(IrOp::Add, graph.Unary(IrOp::Saturate, graph.Uv()),
                                       graph.Uv())) == Unmeasured);
    }

    {
        // 화면을 따라 변하는 문맥 값이다.
        SampleGraph graph;
        const IrValueId camera =
            graph.Pick(graph.Context("CameraVector", 3, IrFrequency::Pixel), {0, 1});
        CHECK(graph.Scale(graph.Binary(IrOp::Add, graph.Uv(), camera)) == Unmeasured);
    }

    {
        // 라이트맵에서 읽는 값도 픽셀마다 다르다.
        SampleGraph graph;
        const IrValueId mask =
            graph.Splat(graph.Context("PrecomputedAoMask", 1, IrFrequency::Pixel));
        CHECK(graph.Scale(graph.Binary(IrOp::Add, graph.Uv(), mask)) == Unmeasured);
    }

    {
        // 인자가 변하는 문맥 값도 변한다.
        SampleGraph graph;
        const IrValueId arguments[] = {graph.Pick(graph.Uv(), {0})};
        const IrValueId varying = graph.Context("Time", 1, IrFrequency::Pixel, arguments);
        CHECK(graph.Scale(graph.Binary(IrOp::Add, graph.Uv(), graph.Splat(varying))) == Unmeasured);
    }

    {
        // (c − (U + V), U − V)다. 빼는 값의 두 계수를 모두 뒤집는다.
        SampleGraph graph;
        const IrValueId u = graph.Pick(graph.Uv(), {0});
        const IrValueId v = graph.Pick(graph.Uv(), {1});
        CHECK(Near(graph.Scale(graph.Append(
                       graph.Binary(IrOp::Subtract, graph.Time(), graph.Binary(IrOp::Add, u, v)),
                       graph.Binary(IrOp::Subtract, u, v))),
                   1.4142135));
    }

    {
        // 두 채널을 더하면 메시마다 배율이 다르다.
        SampleGraph graph;
        CHECK(graph.Scale(graph.Binary(IrOp::Add, graph.Uv(0), graph.Uv(1))) == Unmeasured);
    }

    {
        SampleGraph graph;
        CHECK(graph.Scale(graph.Append(graph.Pick(graph.Uv(0), {0}),
                                       graph.Pick(graph.Uv(1), {1}))) == Unmeasured);
    }

    {
        SampleGraph graph;
        CHECK(Near(graph.Scale(graph.Binary(IrOp::Divide, graph.Unary(IrOp::Negate, graph.Uv()),
                                            graph.Float({4.0f, 4.0f}))),
                   0.25));
    }

    {
        SampleGraph graph;
        CHECK(graph.Scale(graph.Binary(IrOp::Divide, graph.Float({1.0f, 1.0f}), graph.Uv())) ==
              Unmeasured);
    }

    {
        // 변하는 값의 역수는 변한다.
        SampleGraph graph;
        const IrValueId inverse = graph.Unary(IrOp::Reciprocal, graph.Uv());
        CHECK(graph.Scale(graph.Binary(IrOp::Add, graph.Uv(), inverse)) == Unmeasured);
    }

    {
        SampleGraph graph;
        CHECK(graph.Scale(graph.Binary(IrOp::Divide, graph.Uv(), graph.Float({0.0f, 0.0f}))) ==
              Unmeasured);
    }

    {
        // 상수 행과의 Dot은 두 축을 섞은 값이다: (U + 2V, 3V).
        SampleGraph graph;
        const IrValueId mixed = graph.Binary(IrOp::Dot, graph.Float({1.0f, 2.0f}), graph.Uv());
        const IrValueId v =
            graph.Binary(IrOp::Multiply, graph.Pick(graph.Uv(), {1}), graph.Float({3.0f}));
        CHECK(Near(graph.Scale(graph.Append(mixed, v)), 0.8218544));
    }

    {
        SampleGraph graph;
        CHECK(graph.Scale(graph.Unary(IrOp::Saturate, graph.Uv())) == Unmeasured);
    }

    {
        // Double을 거친 좌표다(world 원점이 먼 머티리얼의 좌표).
        SampleGraph graph;
        const IrValueId wide = graph.Take(graph.builder.Convert(graph.Uv(), IrScalar::Double));
        CHECK(Near(graph.Scale(graph.Take(graph.builder.AddressDemote(wide, 0x5))), 1.0));
    }

    {
        SampleGraph graph;
        const IrValueId whole = graph.Take(graph.builder.Convert(graph.Uv(), IrScalar::Int));
        CHECK(graph.Scale(graph.Take(graph.builder.Convert(whole, IrScalar::Float))) == Unmeasured);
    }

    {
        // 텍스처 크기는 픽셀 사이에 변하지 않는다(이웃 texel을 읽는 좌표).
        SampleGraph graph;
        const IrValueId texel = graph.Take(graph.builder.TextureSize(graph.Texture(), true));
        CHECK(Near(graph.Scale(graph.Binary(IrOp::Add, graph.Uv(), texel)), 1.0));
    }
}

// 파라미터는 인수로 남고, 배율은 인스턴스의 값으로 계산한다.
TEST(MaterialTextureSample_ParametersAreFactors) {
    {
        SampleGraph graph;
        const IrValueId tiling = graph.Pick(graph.Vector(1.0, 6.0, 5.0, 3.0), {3, 1});
        CHECK(Near(graph.Scale(graph.Binary(IrOp::Multiply, graph.Uv(), tiling)), 3.0));
        REQUIRE(graph.factors.Size() == 2);
        CHECK(graph.factors[0].row == 0 && graph.factors[0].component == 3);
        CHECK(graph.factors[1].row == 1 && graph.factors[1].component == 1);
        CHECK(!graph.factors[0].divides && !graph.factors[1].divides);

        // 값만 바꾸면 다시 번역하지 않고도 배율이 바뀐다.
        graph.parameters[0].defaults[3] = 0.5;
        CHECK(Near(graph.ScaleOf(graph.samples[0]), 0.5));
        graph.parameters[0].defaults[3] = 0.0;
        CHECK(graph.ScaleOf(graph.samples[0]) == 0.0);
    }

    {
        SampleGraph graph;
        const IrValueId size = graph.Splat(graph.Scalar(8.0));
        CHECK(Near(graph.Scale(graph.Binary(IrOp::Divide, graph.Uv(), size)), 0.125));
        REQUIRE(graph.factors.Size() == 2);
        CHECK(graph.factors[0].divides && graph.factors[1].divides);
        // 0으로 나누면 알 수 없다.
        graph.parameters[0].defaults[0] = 0.0;
        CHECK(graph.ScaleOf(graph.samples[0]) == 0.0);
    }

    {
        // 역수를 곱한 것은 나눈 것과 같다.
        SampleGraph graph;
        const IrValueId size = graph.Splat(
            graph.Unary(IrOp::Reciprocal,
                        graph.Binary(IrOp::Multiply, graph.Scalar(8.0), graph.Float({0.5f}))));
        CHECK(Near(graph.Scale(graph.Binary(IrOp::Multiply, graph.Uv(), size)), 0.25));
    }

    {
        // 인수는 성분마다 넷까지다.
        for (const uint32 count : {4u, 5u}) {
            SampleGraph graph;
            IrValueId uv = graph.Uv();
            for (uint32 index = 0; index < count; ++index) {
                uv = graph.Binary(IrOp::Multiply, uv, graph.Splat(graph.Scalar(2.0)));
            }

            const double scale = graph.Scale(uv);
            CHECK(count == 4 ? Near(scale, 16.0) : scale == Unmeasured);
        }
    }

    {
        // 인수가 같은 두 항만 더할 수 있다. 곱한 순서는 상관없다.
        SampleGraph graph;
        const IrValueId first = graph.Splat(graph.Scalar(2.0));
        const IrValueId second = graph.Splat(graph.Scalar(3.0));
        const IrValueId left =
            graph.Binary(IrOp::Multiply, graph.Binary(IrOp::Multiply, graph.Uv(), first), second);
        const IrValueId right =
            graph.Binary(IrOp::Multiply, graph.Binary(IrOp::Multiply, graph.Uv(), second), first);
        CHECK(Near(graph.Scale(graph.Binary(IrOp::Add, left, right)), 12.0));
    }

    {
        SampleGraph graph;
        const IrValueId left =
            graph.Binary(IrOp::Multiply, graph.Uv(), graph.Splat(graph.Scalar(2.0)));
        CHECK(graph.Scale(graph.Binary(IrOp::Add, left, graph.Uv())) == Unmeasured);
    }

    {
        // 같은 값을 곱하고 나눈 인수는 뒤집어도 같은 순서로 선다: UV × (a ÷ a) + UV ÷ (a ÷ a).
        SampleGraph graph;
        const IrValueId value = graph.Scalar(5.0);
        const IrValueId one = graph.Splat(graph.Binary(IrOp::Divide, value, value));
        CHECK(
            Near(graph.Scale(graph.Binary(IrOp::Add, graph.Binary(IrOp::Multiply, graph.Uv(), one),
                                          graph.Binary(IrOp::Divide, graph.Uv(), one))),
                 2.0));
    }

    {
        // 인수가 너무 많은 값도 변하지 않으므로 더할 수 있다.
        SampleGraph graph;
        IrValueId product = graph.Scalar(2.0);
        for (uint32 index = 0; index < MaxMaterialTextureSampleFactors; ++index) {
            product = graph.Binary(IrOp::Multiply, product, graph.Scalar(2.0));
        }

        CHECK(Near(graph.Scale(graph.Binary(IrOp::Add, graph.Uv(), graph.Splat(product))), 1.0));
    }

    {
        // Frac은 값을 바꾼다. 파라미터의 값을 그대로 쓸 수 없다.
        SampleGraph graph;
        const IrValueId fraction = graph.Unary(IrOp::Frac, graph.Scalar(2.5));
        CHECK(graph.Scale(graph.Binary(IrOp::Multiply, graph.Uv(), graph.Splat(fraction))) ==
              Unmeasured);
    }

    {
        // 파라미터에 더한 값은 인수로 쓸 수 없다.
        SampleGraph graph;
        const IrValueId sum = graph.Binary(IrOp::Add, graph.Scalar(2.0), graph.Float({1.0f}));
        CHECK(graph.Scale(graph.Binary(IrOp::Multiply, graph.Uv(), graph.Splat(sum))) ==
              Unmeasured);
    }
}

// 회전은 특이값을 바꾸지 않는다. 회전의 두 결과가 하나씩 함께 있을 때만 그렇다.
TEST(MaterialTextureSample_FollowsRotation) {
    {
        SampleGraph graph;
        const IrValueId uv = graph.Binary(IrOp::Multiply, graph.Uv(), graph.Float({2.0f, 5.0f}));
        CHECK(Near(graph.Scale(graph.Rotate(uv, graph.Time())), 2.0));
    }

    {
        // 두 결과의 자리를 바꿔도 되고, 같은 값을 곱해도 된다.
        SampleGraph graph;
        const IrValueId rotated = graph.Pick(graph.Rotate(graph.Uv(), graph.Time()), {1, 0});
        CHECK(
            Near(graph.Scale(graph.Binary(IrOp::Multiply, rotated, graph.Splat(graph.Scalar(3.0)))),
                 3.0));
    }

    {
        // 두 번 돌린다.
        SampleGraph graph;
        const IrValueId once = graph.Rotate(graph.Uv(), graph.Time());
        CHECK(Near(graph.Scale(graph.Rotate(once, graph.Scalar(0.7))), 1.0));
    }

    {
        // 상수 각도는 cos와 sin도 상수라 보통의 Dot이 된다(접지 않아도 회전으로 안다).
        SampleGraph graph;
        CHECK(Near(graph.Scale(graph.Rotate(graph.Uv(), graph.Float({0.7f}))), 1.0));
    }

    {
        SampleGraph graph;
        CHECK(graph.Scale(graph.Pick(graph.Rotate(graph.Uv(), graph.Time()), {0, 0})) ==
              Unmeasured);
    }

    {
        // 한 성분만 돌린 값이다.
        SampleGraph graph;
        const IrValueId rotated = graph.Rotate(graph.Uv(), graph.Time());
        CHECK(graph.Scale(graph.Append(graph.Pick(rotated, {0}), graph.Pick(graph.Uv(), {1}))) ==
              Unmeasured);
    }

    {
        SampleGraph graph;
        const IrValueId rotated = graph.Rotate(graph.Uv(), graph.Time());
        CHECK(graph.Scale(graph.Append(graph.Pick(rotated, {1}), graph.Pick(graph.Uv(), {1}))) ==
              Unmeasured);
    }

    {
        // 두 결과에 다른 값을 곱했다. 90도에서 두 축의 배율이 서로 바뀐다.
        SampleGraph graph;
        const IrValueId rotated = graph.Rotate(graph.Uv(), graph.Time());
        CHECK(graph.Scale(graph.Binary(IrOp::Multiply, rotated, graph.Float({2.0f, 5.0f}))) ==
              Unmeasured);
    }

    {
        // 각도가 다른 두 회전에서 하나씩 가져왔다.
        SampleGraph graph;
        const IrValueId first = graph.Rotate(graph.Uv(), graph.Time());
        const IrValueId second = graph.Rotate(graph.Uv(), graph.Scalar(0.3));
        CHECK(graph.Scale(graph.Append(graph.Pick(first, {0}), graph.Pick(second, {1}))) ==
              Unmeasured);
    }

    {
        // 두 행이 수직이 아니다: (cos, sin)과 (sin, cos). 45도에서 한 방향으로만 변한다.
        SampleGraph graph;
        const IrValueId cosine = graph.Unary(IrOp::Cos, graph.Time());
        const IrValueId sine = graph.Unary(IrOp::Sin, graph.Time());
        const IrValueId first = graph.Binary(IrOp::Dot, graph.Append(cosine, sine), graph.Uv());
        const IrValueId second = graph.Binary(IrOp::Dot, graph.Append(sine, cosine), graph.Uv());
        CHECK(graph.Scale(graph.Append(first, second)) == Unmeasured);
    }

    {
        // 거울상은 수직이다: (cos, sin)과 (sin, −cos). Dot의 두 인자를 바꿔 쓴다.
        SampleGraph graph;
        const IrValueId cosine = graph.Unary(IrOp::Cos, graph.Time());
        const IrValueId sine = graph.Unary(IrOp::Sin, graph.Time());
        const IrValueId first = graph.Binary(IrOp::Dot, graph.Uv(), graph.Append(cosine, sine));
        const IrValueId second = graph.Binary(
            IrOp::Dot, graph.Uv(), graph.Append(sine, graph.Unary(IrOp::Negate, cosine)));
        CHECK(Near(graph.Scale(graph.Append(first, second)), 1.0));
    }

    {
        // 각도가 픽셀마다 다르면 회전이 아니다.
        SampleGraph graph;
        CHECK(graph.Scale(graph.Rotate(graph.Uv(), graph.Pick(graph.Uv(1), {0}))) == Unmeasured);
    }

    {
        // 돌리는 값의 한 성분이 변하지 않으면 두 결과가 한 방향으로만 변한다.
        SampleGraph graph;
        const IrValueId flat = graph.Append(graph.Pick(graph.Uv(), {0}), graph.Float({0.25f}));
        CHECK(graph.Scale(graph.Rotate(flat, graph.Time())) == Unmeasured);
    }

    {
        // 회전에 다른 좌표를 더했다.
        SampleGraph graph;
        CHECK(graph.Scale(graph.Binary(IrOp::Add, graph.Rotate(graph.Uv(), graph.Time()),
                                       graph.Uv())) == Unmeasured);
    }

    {
        SampleGraph graph;
        CHECK(graph.Scale(graph.Binary(IrOp::Add, graph.Uv(),
                                       graph.Rotate(graph.Uv(), graph.Time()))) == Unmeasured);
    }
}

// 회전으로 볼 수 없는 행과 짝이다. 하나라도 회전으로 잘못 보면 요구가 실제보다 작아진다.
TEST(MaterialTextureSample_RejectsFalseRotations) {
    // 두 행을 uv에 곱한 좌표의 배율이다.
    const auto turned = [](auto&& rows) noexcept {
        SampleGraph graph;
        const IrValueId cosine = graph.Unary(IrOp::Cos, graph.Time());
        const IrValueId sine = graph.Unary(IrOp::Sin, graph.Time());
        IrValueId first = NoIrValue;
        IrValueId second = NoIrValue;
        rows(graph, cosine, sine, first, second);
        return graph.Scale(graph.Append(graph.Binary(IrOp::Dot, first, graph.Uv()),
                                        graph.Binary(IrOp::Dot, second, graph.Uv())));
    };
    // 온전한 회전이다. 부호는 −1을 곱한 것이고 벡터의 성분이어도 된다.
    CHECK(Near(turned([](SampleGraph& graph, IrValueId cosine, IrValueId sine, IrValueId& first,
                         IrValueId& second) noexcept {
                   const IrValueId negative =
                       graph.Binary(IrOp::Multiply, graph.Splat(sine), graph.Float({-1.0f, -1.0f}));
                   first = graph.Append(cosine, graph.Pick(negative, {1}));
                   second = graph.Append(sine, cosine);
               }),
               1.0));
    // 다른 각도의 cos와 sin이다.
    CHECK(turned([](SampleGraph& graph, IrValueId cosine, IrValueId sine, IrValueId& first,
                    IrValueId& second) noexcept {
              const IrValueId other = graph.Unary(IrOp::Sin, graph.Scalar(0.5));
              first = graph.Append(cosine, graph.Unary(IrOp::Negate, other));
              second = graph.Append(sine, cosine);
          }) == Unmeasured);
    // cos만 둘이다.
    CHECK(turned([](SampleGraph& graph, IrValueId cosine, IrValueId sine, IrValueId& first,
                    IrValueId& second) noexcept {
              first = graph.Append(cosine, graph.Unary(IrOp::Negate, cosine));
              second = graph.Append(sine, cosine);
          }) == Unmeasured);
    // −1이 아닌 값을 곱했다.
    CHECK(turned([](SampleGraph& graph, IrValueId cosine, IrValueId sine, IrValueId& first,
                    IrValueId& second) noexcept {
              first =
                  graph.Append(cosine, graph.Binary(IrOp::Multiply, sine, graph.Float({-2.0f})));
              second = graph.Append(sine, cosine);
          }) == Unmeasured);
    CHECK(turned([](SampleGraph& graph, IrValueId cosine, IrValueId sine, IrValueId& first,
                    IrValueId& second) noexcept {
              const IrValueId scale =
                  graph.Binary(IrOp::Multiply, graph.Scalar(3.0), graph.Float({-1.0f}));
              first = graph.Append(cosine, graph.Binary(IrOp::Multiply, sine, scale));
              second = graph.Append(sine, cosine);
          }) == Unmeasured);

    // 벡터 각도의 두 성분은 다른 각도다.
    const auto vectorAngle = [](bool mixedRow) noexcept {
        SampleGraph graph;
        const IrValueId angle = graph.Append(graph.Time(), graph.Scalar(0.5));
        const IrValueId cosine = graph.Unary(IrOp::Cos, angle);
        const IrValueId sine = graph.Unary(IrOp::Sin, angle);
        const IrValueId first =
            graph.Append(graph.Pick(cosine, {0}), graph.Unary(IrOp::Negate, graph.Pick(sine, {0})));
        const IrValueId second = mixedRow
                                     ? graph.Append(graph.Pick(sine, {0}), graph.Pick(cosine, {1}))
                                     : graph.Append(graph.Pick(sine, {1}), graph.Pick(cosine, {1}));
        return graph.Scale(graph.Append(graph.Binary(IrOp::Dot, first, graph.Uv()),
                                        graph.Binary(IrOp::Dot, second, graph.Uv())));
    };
    CHECK(vectorAngle(false) == Unmeasured && vectorAngle(true) == Unmeasured);

    {
        // 같은 각도로 돌린 다른 두 값에서 하나씩 가져왔다.
        SampleGraph graph;
        const IrValueId swapped = graph.Rotate(graph.Pick(graph.Uv(), {1, 0}), graph.Time());
        const IrValueId plain = graph.Rotate(graph.Uv(), graph.Time());
        CHECK(graph.Scale(graph.Append(graph.Pick(plain, {0}), graph.Pick(swapped, {1}))) ==
              Unmeasured);
    }

    {
        // 다른 두 회전에 같은 값을 곱하고 하나씩 가져왔다.
        SampleGraph graph;
        const IrValueId two = graph.Float({2.0f, 2.0f});
        const IrValueId first =
            graph.Binary(IrOp::Multiply, graph.Rotate(graph.Uv(), graph.Time()), two);
        const IrValueId second =
            graph.Binary(IrOp::Multiply, graph.Rotate(graph.Uv(), graph.Scalar(0.3)), two);
        CHECK(graph.Scale(graph.Append(graph.Pick(first, {0}), graph.Pick(second, {1}))) ==
              Unmeasured);
    }

    {
        // 한 성분에만 파라미터를 곱했다.
        SampleGraph graph;
        const IrValueId stretch = graph.Append(graph.Scalar(3.0), graph.Float({1.0f}));
        CHECK(graph.Scale(graph.Binary(IrOp::Multiply, graph.Rotate(graph.Uv(), graph.Time()),
                                       stretch)) == Unmeasured);
    }

    {
        // 돌리는 값의 두 성분이 한 회전의 두 결과가 아니다.
        SampleGraph graph;
        const IrValueId first = graph.Rotate(graph.Uv(), graph.Time());
        const IrValueId second = graph.Rotate(graph.Uv(), graph.Scalar(0.3));
        const IrValueId mixed = graph.Append(graph.Pick(first, {0}), graph.Pick(second, {1}));
        CHECK(graph.Scale(graph.Rotate(mixed, graph.Scalar(0.7))) == Unmeasured);
    }

    {
        SampleGraph graph;
        const IrValueId rotated = graph.Rotate(graph.Uv(), graph.Time());
        CHECK(graph.Scale(graph.Rotate(graph.Pick(rotated, {0, 0}), graph.Scalar(0.7))) ==
              Unmeasured);
    }

    // 돌리는 값의 한 성분이 변하지 않아도 두 결과는 모두 변한다.
    for (const uint8 flat : {uint8{0}, uint8{1}}) {
        SampleGraph graph;
        const IrValueId still = graph.Float({0.25f});
        const IrValueId moving = graph.Pick(graph.Uv(), {0});
        const IrValueId line =
            flat == 0 ? graph.Append(still, moving) : graph.Append(moving, still);
        const IrValueId rotated = graph.Rotate(line, graph.Time());
        const IrValueId offset = graph.Splat(graph.Pick(rotated, {flat}));
        CHECK(graph.Scale(graph.Binary(IrOp::Add, graph.Uv(), offset)) == Unmeasured);
    }

    {
        // 정점이 돌린 값의 첫 성분과, 그것을 픽셀에서 다시 돌린 값의 둘째 성분이다. 값 번호는 같다.
        SampleGraph graph;
        const IrValueId rotated = graph.Rotate(graph.Uv(), graph.Time());
        graph.Output(IrEntry::Vertex, "CustomizedUv0", rotated);
        CHECK(graph.Scale(graph.Append(graph.Pick(graph.Uv(), {0}), graph.Pick(rotated, {1}))) ==
              Unmeasured);
    }
}

// 픽셀의 TexCoord는 정점이 계산한 맞춤 UV를 보간한 것이다.
TEST(MaterialTextureSample_FollowsCustomizedUvs) {
    {
        // 맞춤 UV가 다른 채널의 두 배다. 픽셀에서 다시 세 배 한다.
        SampleGraph graph;
        graph.Output(IrEntry::Vertex, "CustomizedUv0",
                     graph.Binary(IrOp::Multiply, graph.Uv(2), graph.Float({2.0f, 2.0f})));
        CHECK(Near(graph.Scale(graph.Binary(IrOp::Multiply, graph.Uv(), graph.Float({3.0f, 3.0f}))),
                   6.0));
        CHECK(graph.samples[0].uvChannel == 2);
    }

    {
        // 연결하지 않은 맞춤 UV의 식은 자기 채널의 TexCoord다(값 번호가 픽셀의 것과 같다).
        SampleGraph graph;
        graph.Output(IrEntry::Vertex, "CustomizedUv0", graph.Uv());
        CHECK(Near(graph.Scale(graph.Uv()), 1.0));
    }

    {
        // 정점의 Frac은 기울기를 지키지 않는다. 픽셀의 Frac은 지킨다.
        SampleGraph graph;
        const IrValueId tiled =
            graph.Binary(IrOp::Multiply, graph.Uv(1), graph.Float({4.1f, 4.1f}));
        graph.Output(IrEntry::Vertex, "CustomizedUv0", graph.Unary(IrOp::Frac, tiled));
        CHECK(graph.Scale(graph.Uv()) == Unmeasured);
    }

    {
        SampleGraph graph;
        const IrValueId tiled =
            graph.Binary(IrOp::Multiply, graph.Uv(1), graph.Float({4.0f, 4.0f}));
        CHECK(Near(graph.Scale(graph.Unary(IrOp::Frac, tiled)), 4.0));
    }

    {
        SampleGraph graph;
        const IrValueId tiled =
            graph.Binary(IrOp::Multiply, graph.Uv(1), graph.Float({4.0f, 4.0f}));
        CHECK(Near(graph.Scale(graph.Binary(IrOp::Fmod, tiled, graph.Float({1.0f, 1.0f}))), 4.0));
    }

    {
        SampleGraph graph;
        const IrValueId tiled =
            graph.Binary(IrOp::Multiply, graph.Uv(1), graph.Float({4.1f, 4.1f}));
        graph.Output(IrEntry::Vertex, "CustomizedUv0",
                     graph.Binary(IrOp::Fmod, tiled, graph.Float({1.0f, 1.0f})));
        CHECK(graph.Scale(graph.Uv()) == Unmeasured);
    }

    {
        // 나누는 값이 변하면 이음매의 자리도 변한다.
        SampleGraph graph;
        CHECK(graph.Scale(graph.Binary(IrOp::Fmod, graph.Uv(), graph.Uv(1))) == Unmeasured);
    }

    {
        // 이전 프레임의 정점 결과와 이름이 비슷한 결과는 맞춤 UV가 아니다.
        SampleGraph graph;
        const IrValueId tiled = graph.Binary(IrOp::Multiply, graph.Uv(), graph.Float({9.0f, 9.0f}));
        graph.Output(IrEntry::VertexPrevious, "CustomizedUv0", tiled);
        graph.Output(IrEntry::Vertex, "CustomizedUv0Other", tiled);
        CHECK(Near(graph.Scale(graph.Uv()), 1.0));
    }

    {
        // VertexInterpolator의 값이다. 정점마다 다른 문맥 값은 삼각형 안에서 변한다.
        SampleGraph graph;
        const IrValueId moved = graph.Binary(IrOp::Add, graph.Uv(1), graph.Splat(graph.Time()));
        CHECK(Near(graph.Scale(graph.Take(graph.builder.Interpolate(moved))), 1.0));
        CHECK(graph.samples[0].uvChannel == 1);
    }

    {
        SampleGraph graph;
        const IrValueId perVertex = graph.Context("Time", 1, IrFrequency::Vertex);
        const IrValueId moved = graph.Binary(IrOp::Add, graph.Uv(1), graph.Splat(perVertex));
        CHECK(graph.Scale(graph.Take(graph.builder.Interpolate(moved))) == Unmeasured);
    }

    {
        // 채널 번호가 상수가 아니다.
        SampleGraph graph;
        const IrValueId index[] = {graph.Take(graph.builder.Convert(graph.Time(), IrScalar::UInt))};
        CHECK(graph.Scale(graph.Context("TexCoord", 2, IrFrequency::Pixel, index)) == Unmeasured);
    }
}

// mip을 정하는 방식마다 배율이 다르다. 관찰 지점의 bias는 따로 세므로 뗀다.
TEST(MaterialTextureSample_MipModes) {
    const auto biased = [](float bias, bool swapped) noexcept {
        SampleGraph graph;
        const IrValueId view = graph.Context("MaterialTextureMipBias", 1);
        IrValueId value = view;
        if (bias != 0.0f) {
            const IrValueId own = graph.Float({bias});
            value =
                swapped ? graph.Binary(IrOp::Add, view, own) : graph.Binary(IrOp::Add, own, view);
        }

        graph.Output(
            IrEntry::Surface, "BaseColor",
            graph.Sample(graph.Texture(), graph.Uv(), Mips(IrTextureMipMode::Bias), value));
        return graph.Only();
    };
    CHECK(Near(biased(0.0f, false), 1.0));
    CHECK(Near(biased(1.0f, false), 2.0));
    CHECK(Near(biased(-2.0f, true), 0.25));

    {
        // 파라미터인 bias와 변하는 bias다.
        SampleGraph graph;
        graph.Output(IrEntry::Surface, "BaseColor",
                     graph.Sample(graph.Texture(), graph.Uv(), Mips(IrTextureMipMode::Bias),
                                  graph.Scalar(1.0)));
        CHECK(graph.Only() == Unmeasured);
    }

    {
        SampleGraph graph;
        graph.Output(IrEntry::Surface, "BaseColor",
                     graph.Sample(graph.Texture(), graph.Uv(), Mips(IrTextureMipMode::Bias),
                                  graph.Pick(graph.Uv(1), {0})));
        CHECK(graph.Only() == Unmeasured);
    }

    {
        SampleGraph graph;
        graph.Output(IrEntry::Surface, "BaseColor",
                     graph.Sample(graph.Texture(), graph.Uv(), Mips(IrTextureMipMode::Level),
                                  graph.Float({0.0f})));
        CHECK(graph.Only() == Unmeasured);
    }

    // 명시 미분은 두 미분이 같은 값의 것일 때만 그 값의 배율이다. 좌표는 보지 않는다.
    const auto gradient = [](bool viewMultiply, bool sameValue, bool swapped) noexcept {
        SampleGraph graph;
        const IrValueId source =
            graph.Binary(IrOp::Multiply, graph.Uv(), graph.Float({4.0f, 4.0f}));
        IrValueId ddx = graph.Unary(swapped ? IrOp::Ddy : IrOp::Ddx, source);
        IrValueId ddy =
            graph.Unary(swapped ? IrOp::Ddx : IrOp::Ddy, sameValue ? source : graph.Uv());
        if (viewMultiply) {
            const IrValueId multiply =
                graph.Splat(graph.Context("MaterialTextureDerivativeMultiply", 1));
            ddx = graph.Binary(IrOp::Multiply, ddx, multiply);
            ddy = graph.Binary(IrOp::Multiply, multiply, ddy);
        }

        graph.Output(IrEntry::Surface, "BaseColor",
                     graph.Sample(graph.Texture(), graph.Unary(IrOp::Saturate, graph.Uv()),
                                  Mips(IrTextureMipMode::Gradient), ddx, ddy));
        return graph.Only();
    };
    CHECK(Near(gradient(false, true, false), 4.0));
    CHECK(Near(gradient(true, true, false), 4.0));
    CHECK(gradient(false, false, false) == Unmeasured);
    CHECK(gradient(false, true, true) == Unmeasured);
    // 두 미분이 한 축의 것이거나, 관찰 지점의 배율이 아닌 값을 곱했다.
    const auto derivatives = [](IrOp first, IrOp second, bool scaled) noexcept {
        SampleGraph graph;
        IrValueId ddx = graph.Unary(first, graph.Uv());
        IrValueId ddy = graph.Unary(second, graph.Uv());
        if (scaled) {
            const IrValueId half = graph.Splat(graph.Scalar(0.5));
            ddx = graph.Binary(IrOp::Multiply, ddx, half);
            ddy = graph.Binary(IrOp::Multiply, ddy, half);
        }

        graph.Output(
            IrEntry::Surface, "BaseColor",
            graph.Sample(graph.Texture(), graph.Uv(), Mips(IrTextureMipMode::Gradient), ddx, ddy));
        return graph.Only();
    };
    CHECK(Near(derivatives(IrOp::Ddx, IrOp::Ddy, false), 1.0));
    CHECK(derivatives(IrOp::Ddx, IrOp::Ddx, false) == Unmeasured);
    CHECK(derivatives(IrOp::Ddy, IrOp::Ddy, false) == Unmeasured);
    CHECK(derivatives(IrOp::Ddx, IrOp::Ddy, true) == Unmeasured);

    {
        IrTextureSampleDesc gather;
        gather.gather = IrTextureGather::Red;
        SampleGraph graph;
        graph.Output(IrEntry::Surface, "BaseColor",
                     graph.Sample(graph.Texture(), graph.Uv(), gather));
        CHECK(graph.Only() == Unmeasured);
    }

    {
        IrTextureSampleDesc decal;
        decal.decal = true;
        SampleGraph graph;
        graph.Output(IrEntry::Surface, "BaseColor",
                     graph.Sample(graph.Texture(), graph.Uv(), decal));
        CHECK(graph.Only() == Unmeasured);
    }
}

// 텍스처의 종류마다 보는 좌표가 다르다.
TEST(MaterialTextureSample_TextureKinds) {
    const auto scale = [](IrTextureKind kind, uint8 components, bool layerVaries) noexcept {
        SampleGraph graph;
        const IrValueId tiled = graph.Binary(IrOp::Multiply, graph.Uv(), graph.Float({2.0f, 2.0f}));
        const IrValueId extra =
            layerVaries ? graph.Unary(IrOp::Floor, graph.Pick(graph.Uv(), {0})) : graph.Time();
        IrValueId coordinates = tiled;
        for (uint8 index = 2; index < components; ++index) {
            coordinates = graph.Append(coordinates, extra);
        }

        graph.Output(IrEntry::Surface, "BaseColor",
                     graph.Sample(graph.Texture(1, kind), coordinates));
        return graph.Only();
    };
    CHECK(Near(scale(IrTextureKind::External, 2, false), 2.0));
    CHECK(Near(scale(IrTextureKind::Texture2DArray, 3, true), 2.0));
    CHECK(Near(scale(IrTextureKind::Texture3D, 3, false), 2.0));
    CHECK(scale(IrTextureKind::Texture3D, 3, true) == Unmeasured);
    CHECK(scale(IrTextureKind::TextureCube, 3, false) == Unmeasured);
    CHECK(scale(IrTextureKind::TextureCubeArray, 4, false) == Unmeasured);

    {
        // 3D 좌표의 셋째 성분도 배율에 든다: (U, U, V).
        SampleGraph graph;
        CHECK(Near(graph.Scale(graph.Pick(graph.Uv(), {0, 0, 1})), 1.0));
    }

    {
        SampleGraph graph;
        CHECK(Near(graph.Scale(graph.Append(graph.Time(), graph.Uv())), 1.0));
    }

    {
        // 돌린 두 성분과 다른 축이 함께 있어도 짝이 맞는다.
        SampleGraph graph;
        const IrValueId rotated = graph.Rotate(graph.Uv(), graph.Time());
        CHECK(Near(graph.Scale(graph.Append(rotated, graph.Pick(graph.Uv(), {0}))), 1.0));
    }
}

// 화면의 UV 변화로 mip을 고르지 않는 표본이다.
TEST(MaterialTextureSample_StagesThatPickFixedMips) {
    for (const IrEntry entry :
         {IrEntry::Vertex, IrEntry::VertexPrevious, IrEntry::CustomOutputVertex,
          IrEntry::CustomOutputVertexPrevious, IrEntry::Displacement}) {
        SampleGraph graph;
        const IrValueId sample = graph.Sample(graph.Texture(), graph.Uv());
        graph.Output(entry, "Height", graph.Unary(IrOp::Abs, sample));
        CHECK(graph.Only() == Unmeasured);
    }

    for (const IrEntry entry : {IrEntry::Surface, IrEntry::Opacity, IrEntry::OpacityMask,
                                IrEntry::PixelDepthOffset, IrEntry::CustomOutput, IrEntry::Preview,
                                IrEntry::Normal, IrEntry::LayeredSurface, IrEntry::Transmittance}) {
        SampleGraph graph;
        graph.Output(entry, "Value", graph.Sample(graph.Texture(), graph.Uv()));
        CHECK(Near(graph.Only(), 1.0));
    }

    {
        // 정점에서 읽어 보간한다.
        SampleGraph graph;
        const IrValueId sample = graph.Sample(graph.Texture(), graph.Uv());
        graph.Output(IrEntry::Surface, "BaseColor",
                     graph.Take(graph.builder.Interpolate(graph.Unary(IrOp::Abs, sample))));
        CHECK(graph.Only() == Unmeasured);
    }

    {
        // 같은 표본을 픽셀과 변위가 함께 쓴다.
        SampleGraph graph;
        const IrValueId sample = graph.Sample(graph.Texture(), graph.Uv());
        graph.Output(IrEntry::Surface, "BaseColor", sample);
        graph.Output(IrEntry::Displacement, "Displacement", sample);
        CHECK(graph.Only() == Unmeasured);
    }
}

// slot마다 항목이 하나 이상 있고 slot 번호 순이다. 다르게 읽는 것마다 하나이고, 하나라도 재지
// 못하면 그것만 남는다.
TEST(MaterialTextureSample_EverySlotHasEntries) {
    SampleGraph graph;
    const IrValueId doubled = graph.Binary(IrOp::Multiply, graph.Uv(), graph.Float({2.0f, 2.0f}));
    const IrValueId tiled =
        graph.Binary(IrOp::Multiply, graph.Uv(), graph.Splat(graph.Scalar(7.0)));
    const IrValueId unknown = graph.Unary(IrOp::Saturate, graph.Uv());
    // 1: 세 가지 배율로 네 번 읽는다. 2: 크기만 읽는다. 3: 한 번은 재지 못한다. 4: SVT다. 5: 런타임
    // 가상 텍스처다.
    IrValueId sum = graph.Sample(graph.Texture(1), graph.Uv());
    const auto add = [&graph, &sum](IrValueId value) noexcept {
        sum = graph.Binary(IrOp::Add, sum, value);
    };
    add(graph.Sample(graph.Texture(1), doubled));
    add(graph.Sample(graph.Texture(1), tiled));
    IrTextureSampleDesc normal;
    normal.samplerType = 1;
    add(graph.Sample(graph.Texture(1), doubled, normal));
    add(graph.Splat(graph.Pick(graph.Take(graph.builder.TextureSize(graph.Texture(2), false)), {0}),
                    4));
    add(graph.Sample(graph.Texture(3), graph.Uv()));
    add(graph.Sample(graph.Texture(3), unknown));
    const IrValueId volume = graph.Texture(4, IrTextureKind::SparseVolumeTexture);
    add(graph.Take(
        graph.builder.SparseVolumeTileData(volume, graph.Float({0.0f, 0.0f, 0.0f}), 0, false)));
    const IrValueId ground = graph.Texture(5, IrTextureKind::RuntimeVirtualTexture);
    const IrValueId pages = graph.Take(
        graph.builder.VirtualTextureLoad(ground, graph.Uv(), graph.Float({0.0f, 0.0f, 0.0f, 0.0f}),
                                         graph.Float({0.0f}), 0, false, true));
    add(graph.Take(graph.builder.VirtualTextureSample(ground, pages, 0)));
    graph.Output(IrEntry::Surface, "BaseColor", sum);
    REQUIRE(graph.Find());
    REQUIRE(graph.module.Textures().Size() == 5);

    usize read = 0;
    double scales[3] = {};
    for (const MaterialTextureSample& sample : graph.samples) {
        const IrTexture& texture = graph.module.Textures()[sample.texture];
        const double scale = graph.ScaleOf(sample);
        if (texture.id.low == 1) {
            REQUIRE(read < 3);
            scales[read++] = scale;
        } else {
            CHECK(scale == (texture.id.low == 3 ? Unmeasured : NotSampled));
        }
    }

    CHECK(read == 3 && graph.samples.Size() == 7);
    CHECK(Near(scales[0], 1.0) && Near(scales[1], 2.0) && Near(scales[2], 7.0));
}

// 채널, 계수, 인수 가운데 하나만 달라도 다른 항목이다. 다른 텍스처의 항목과는 섞이지 않는다. 다시
// 구하면 앞의 결과를 지운다.
TEST(MaterialTextureSample_DifferentReadsAreSeparate) {
    SampleGraph graph;
    const IrValueId uv = graph.Uv();
    const IrValueId narrow = graph.Splat(graph.Scalar(3.0));
    const IrValueId wide = graph.Splat(graph.Scalar(5.0));
    const IrValueId coordinates[] = {uv,
                                     graph.Uv(1),
                                     graph.Binary(IrOp::Multiply, uv, graph.Float({4.0f, 1.0f})),
                                     graph.Binary(IrOp::Multiply, uv, graph.Float({1.0f, 0.5f})),
                                     graph.Binary(IrOp::Multiply, uv, narrow),
                                     graph.Binary(IrOp::Multiply, uv, wide)};
    constexpr double Scales[] = {1.0, 1.0, 1.0, 0.5, 3.0, 5.0};
    constexpr usize ReadCount = 6;
    IrValueId sum = graph.Sample(graph.Texture(2), uv);
    for (const IrValueId coordinate : coordinates) {
        sum = graph.Binary(IrOp::Add, sum, graph.Sample(graph.Texture(1), coordinate));
    }

    graph.Output(IrEntry::Surface, "BaseColor", sum);
    REQUIRE(graph.Find());
    REQUIRE(FindMaterialTextureSamples(graph.module, graph.samples, graph.factors));
    REQUIRE((graph.samples.Size() == ReadCount + 1 && graph.factors.Size() == 4));
    usize read = 0;
    for (const MaterialTextureSample& sample : graph.samples) {
        const double scale = graph.ScaleOf(sample);
        if (graph.module.Textures()[sample.texture].id.low == 2) {
            CHECK(Near(scale, 1.0));
            continue;
        }

        REQUIRE(read < ReadCount);
        CHECK(Near(scale, Scales[read]) && sample.uvChannel == (read == 1 ? 1 : 0));
        ++read;
    }
}

// Custom HLSL에 넘긴 텍스처는 어떻게 읽는지 모르고, 그 결과는 어떻게 변하는지 모른다.
TEST(MaterialTextureSample_CustomArgumentsAreUnmeasured) {
    SampleGraph graph;
    const IrValueId texture =
        graph.Take(graph.builder.SampledTexture(graph.Texture(), IrSamplerSource::Own));
    IrCustomTable& functions = graph.builder.CustomFunctions();
    REQUIRE(functions.Begin(Guid{1, 1}, IrCustomContext::Pixel, IrFloat(4),
                            "return Texture2DSample(Map, MapSampler, Uv * 0.1);", false));
    REQUIRE(functions.AddArgument("Map", IrTextureType(IrTextureKind::Texture2D)));
    REQUIRE(functions.AddArgument("Uv", IrFloat(2)));
    auto function = functions.End();
    REQUIRE(function);
    const IrValueId arguments[] = {texture, graph.Uv()};
    const IrValueId custom = graph.Take(graph.builder.CustomCall(function.Value(), arguments));
    graph.Output(IrEntry::Surface, "BaseColor",
                 graph.Binary(IrOp::Add, custom, graph.Sample(texture, graph.Uv())));
    CHECK(graph.Only() == Unmeasured);

    // 인자가 없는 함수도 화면 좌표를 읽을 수 있다.
    SampleGraph shifted;
    IrCustomTable& table = shifted.builder.CustomFunctions();
    REQUIRE(table.Begin(Guid{1, 2}, IrCustomContext::Pixel, IrFloat(2),
                        "return Parameters.SvPosition.xy;", false));
    auto position = table.End();
    REQUIRE(position);
    const IrValueId offset = shifted.Take(shifted.builder.CustomCall(position.Value(), {}));
    CHECK(shifted.Scale(shifted.Binary(IrOp::Add, shifted.Uv(), offset)) == Unmeasured);
}

} // namespace material_texture_sample_tests_file
