#include "DemoCapture.h"
#include "DemoLog.h"
#include "SurfaceSelfTest.h"
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/ScopeExit.h>
#include <UiCore/DrawBatch.h>
#include <UiCore/PaintList.h>
#include <UiRender/GlassShading.h>
#include <UiRender/VectorImageAtlas.h>

// 거리장 모양 유리 self-test다(Docs/Design/UiToolkit 43.8절 9 — LQ4b). 실제 장치(D3D11 WARP)에서
// SVG 원 거리장 유리와 같은 크기 해석 원 유리를 같은 자리에 따로 그려 비교하고, 원 밖 모서리가
// 원본인지, 해석 상자와 그룹에서 이어지는지, 페이지가 다른 멤버를 나누는지 본다.
namespace rocks::ui {

namespace {

constexpr uint32 FieldTestWidth = 96;
constexpr uint32 FieldTestHeight = 48;
constexpr LinearColor FieldTestClear{0, 0, 0, 1};
constexpr LinearColor FieldTestBlack{0, 0, 0, 1};
constexpr LinearColor FieldTestGray{0.5f, 0.5f, 0.5f, 1};

// 기울기 배경: 빨강은 x마다, 초록은 y마다 오른다(byte 기준 시작 24, x당 2, y당 4). 밀림 오차가 색
// 차로 바로 보이고 줄무늬처럼 경계에서 튀지 않는다.
constexpr float GradientBase = 24.0f;
constexpr float GradientRedStep = 2.0f;
constexpr float GradientGreenStep = 4.0f;
constexpr float GradientBlue = 0.5f;
constexpr float ByteMax = 255.0f;

// 원 유리 [28, 68) x [4, 44)다(반경 20 — 해석 원은 반경 = 반 변).
constexpr float CircleLeft = 28.0f;
constexpr float CircleTop = 4.0f;
constexpr float CircleSize = 40.0f;
// 해석 원과 거리장 원의 채널당 허용 차(byte)와 원본 그대로로 볼 허용 차다.
constexpr int32 FieldMatchSlack = 6;
constexpr int32 FieldOriginalSlack = 2;
// 화소 가운데가 경계에서 이 거리 안인 띠의 허용 차(byte)다(1의 설명).
constexpr float FieldEdgeBand = 0.5f;
constexpr int32 FieldEdgeSlack = 32;
// 원 밖 모서리 검사 자리(rect 모서리에서 안쪽으로 1 화소 — 원까지 약 6 밖)다.
constexpr uint32 CornerInset = 1;

// 그룹 검사: 회색 바탕에 검정 색조 거리장 원 (8, 8)-(40, 40)과 해석 상자 (48, 8)-(80, 40), 틈 8,
// k 24. 틈 가운데 (44, 24)는 두 거리 4가 -2로 이어져 검정이다.
constexpr float GroupCircleLeft = 8.0f;
constexpr float GroupBoxLeft = 48.0f;
constexpr float GroupShapeTop = 8.0f;
constexpr float GroupShapeSize = 32.0f;
constexpr float FieldGroupMerge = 24.0f;
constexpr uint32 FieldGapX = 44;
constexpr uint32 FieldGapY = 24;
constexpr int32 FieldDarkLimit = 32;
constexpr GlassGroupKey FieldGroupKey = 7;

// 페이지 나눔 검사: 띠 4(턱·띠·합칠 거리 0)로 1000 x 1000 거리장이 페이지 하나를 거의 채워 다음
// 992 x 992는 새 페이지에 간다.
constexpr float FirstPageSize = 1000.0f;
constexpr float SecondPageSize = 992.0f;

// 반경 16 원 SVG다(흰 채움 — 덮임만 쓴다).
constexpr char FieldCircleSvg[] =
    "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"32\" height=\"32\" viewBox=\"0 0 32 32\">"
    "<circle cx=\"16\" cy=\"16\" r=\"16\" fill=\"#ffffff\"/></svg>";

enum GlassFieldFailure : int {
    GlassFieldRenderFailed = 190,
    GlassFieldMismatch = 191,
    GlassFieldOutsideChanged = 192,
    GlassFieldNotJoined = 193,
    GlassFieldPagesMerged = 194
};

int32 FieldChannel(const Array<uint8>& rgba, uint32 x, uint32 y, uint32 channel) noexcept {
    return rgba[(static_cast<usize>(y) * FieldTestWidth + x) * 4 + channel];
}

bool AddFieldGradient(PaintList& list) noexcept {
    for (uint32 y = 0; y < FieldTestHeight; ++y) {
        for (uint32 x = 0; x < FieldTestWidth; ++x) {
            const LinearColor color{
                (GradientBase + GradientRedStep * static_cast<float>(x)) / ByteMax,
                (GradientBase + GradientGreenStep * static_cast<float>(y)) / ByteMax, GradientBlue,
                1};
            const PaintBox pixel{
                Geometry::Root({1, 1}, {1, 0, 0, 1, static_cast<float>(x), static_cast<float>(y)}),
                color, 0};
            if (!list.TryAddBox(pixel)) {
                return false;
            }
        }
    }

    return true;
}

bool AddFieldGray(PaintList& list) noexcept {
    const PaintBox gray{
        Geometry::Root({static_cast<float>(FieldTestWidth), static_cast<float>(FieldTestHeight)},
                       {}),
        FieldTestGray, 0};
    return list.TryAddBox(gray).IsOk();
}

// 굴절만 보는 유리 값이다(흐림·색조·채도·반사광·분산 없음).
GlassPaint FieldRefraction() noexcept {
    GlassPaint glass;
    glass.style.blurStrength = 0.0f;
    glass.style.dispersion = 0.0f;
    glass.style.saturation = 1.0f;
    glass.style.brightness = 1.0f;
    glass.style.tint = {0, 0, 0, 0};
    glass.style.rimIntensity = 0.0f;
    glass.style.rimBackIntensity = 0.0f;
    return glass;
}

} // namespace

int VerifyGlassField(Allocator& allocator, LaneUiRenderer& renderer) noexcept {
    auto target =
        renderer.CreateRenderTarget(FieldTestWidth, FieldTestHeight, UiTextureSampling::Image);
    if (!target) {
        return GlassFieldRenderFailed;
    }

    ROCKS_ON_SCOPE_EXIT {
        renderer.ReleaseTexture(target.Value());
    };
    VectorImageAtlas atlas(allocator, renderer);
    auto circle = atlas.Register("SelfTest/GlassFieldCircle",
                                 Span<const uint8>(reinterpret_cast<const uint8*>(FieldCircleSvg),
                                                   sizeof(FieldCircleSvg) - 1));
    if (!circle) {
        Log::Error(LogUiDemo, "Glass field: the circle SVG could not be registered ({Error})",
                   ErrorCodeName(circle.Error()));
        return GlassFieldRenderFailed;
    }

    PaintList list(allocator);
    list.SetVectorImageResolver(&atlas);
    DrawBatch batch(allocator);
    UiDrawBuffer buffer(allocator);
    const auto draw = [&](Array<uint8>& pixels) noexcept {
        return batch.Build(list) && atlas.Upload() &&
               DrawAndCapture(renderer, buffer, target.Value(), FieldTestWidth, FieldTestHeight,
                              FieldTestClear, batch, pixels) &&
               pixels.Size() == static_cast<usize>(FieldTestWidth) * FieldTestHeight * 4;
    };
    const Geometry circleGeometry =
        Geometry::Root({CircleSize, CircleSize}, {1, 0, 0, 1, CircleLeft, CircleTop});
    // 배경만, 해석 원, 거리장 원을 같은 자리에 따로 그린다.
    Array<uint8> background(allocator);
    Array<uint8> analytic(allocator);
    Array<uint8> field(allocator);
    list.Clear();
    if (!AddFieldGradient(list) || !draw(background)) {
        return GlassFieldRenderFailed;
    }

    GlassPaint round = FieldRefraction();
    const float radius = CircleSize * 0.5f;
    round.shape.cornerRadius = {radius, radius, radius, radius};
    list.Clear();
    if (!AddFieldGradient(list) || !list.TryAddGlass(circleGeometry, round, 1) || !draw(analytic)) {
        return GlassFieldRenderFailed;
    }

    GlassPaint shaped = FieldRefraction();
    shaped.shape.fieldImage = circle.Value();
    list.Clear();
    if (!AddFieldGradient(list)) {
        return GlassFieldRenderFailed;
    }

    if (auto added = list.TryAddGlass(circleGeometry, shaped, 1); !added) {
        Log::Error(LogUiDemo, "Glass field: the field glass could not be recorded ({Error})",
                   ErrorCodeName(added.Error()));
        return GlassFieldRenderFailed;
    }

    if (!draw(field)) {
        return GlassFieldRenderFailed;
    }

    // 1. 원 rect 안 화소가 해석 원과 채널당 허용 차 안이다. 화소 가운데가 경계에서 반 화소 안인
    // 띠는 느슨하게 본다: 턱 기울기가 경계에서 무한이라 거리 0.1 화소 차(nanosvg가 원을 안쪽
    // 다각형으로 그린 오차)가 밀림 몇 화소가 된다(측정 19/255).
    const auto left = static_cast<uint32>(CircleLeft);
    const auto top = static_cast<uint32>(CircleTop);
    const auto size = static_cast<uint32>(CircleSize);
    const Vec4 corners4 = round.shape.cornerRadius;
    int32 worst[2] = {0, 0};
    uint32 worstX[2] = {0, 0};
    uint32 worstY[2] = {0, 0};
    for (uint32 y = top; y < top + size; ++y) {
        for (uint32 x = left; x < left + size; ++x) {
            const Vec2 local{static_cast<float>(x - left) + 0.5f,
                             static_cast<float>(y - top) + 0.5f};
            const float distance =
                SampleGlassShape(local, {CircleSize, CircleSize}, corners4, 0.0f).distance;
            const usize band = math::Abs(distance) < FieldEdgeBand ? 1 : 0;
            for (uint32 channel = 0; channel < 3; ++channel) {
                const int32 difference = math::Abs(FieldChannel(field, x, y, channel) -
                                                   FieldChannel(analytic, x, y, channel));
                if (difference > worst[band]) {
                    worst[band] = difference;
                    worstX[band] = x;
                    worstY[band] = y;
                }
            }
        }
    }

    const int32 allowed[2] = {FieldMatchSlack, FieldEdgeSlack};
    for (usize band = 0; band < 2; ++band) {
        if (worst[band] > allowed[band]) {
            Log::Error(LogUiDemo,
                       "Glass field: the field circle differs from the analytic circle by {Worst} "
                       "at ({X}, {Y}) (allowed {Allowed}{Band})",
                       worst[band], worstX[band], worstY[band], allowed[band],
                       band == 1 ? " in the edge band" : "");
            return GlassFieldMismatch;
        }
    }

    // 2. 원 밖 rect 모서리는 원본 그대로다.
    const uint32 corners[][2] = {{left + CornerInset, top + CornerInset},
                                 {left + size - 1 - CornerInset, top + CornerInset},
                                 {left + CornerInset, top + size - 1 - CornerInset},
                                 {left + size - 1 - CornerInset, top + size - 1 - CornerInset}};
    for (const auto& corner : corners) {
        for (uint32 channel = 0; channel < 3; ++channel) {
            const int32 difference =
                math::Abs(FieldChannel(field, corner[0], corner[1], channel) -
                          FieldChannel(background, corner[0], corner[1], channel));
            if (difference > FieldOriginalSlack) {
                Log::Error(LogUiDemo,
                           "Glass field: the rect corner ({X}, {Y}) outside the circle changed by "
                           "{Difference}",
                           corner[0], corner[1], difference);
                return GlassFieldOutsideChanged;
            }
        }
    }

    // 3. 거리장 원과 해석 상자가 그룹에서 한 명령으로 이어진다.
    const Geometry space = Geometry::Root(
        {static_cast<float>(FieldTestWidth), static_cast<float>(FieldTestHeight)}, {});
    const auto member = [&](float memberLeft, VectorImageKey key, float memberSize,
                            const GlassStyle& style) noexcept {
        GlassPaint glass;
        glass.style = style;
        glass.group = FieldGroupKey;
        glass.space = space;
        glass.shape.rect = {{memberLeft, GroupShapeTop},
                            {memberLeft + memberSize, GroupShapeTop + memberSize}};
        glass.shape.fieldImage = key;
        return list.TryAddGlass(
            Geometry::Root({memberSize, memberSize}, {1, 0, 0, 1, memberLeft, GroupShapeTop}),
            glass, 1);
    };
    GlassStyle darkStyle = FieldRefraction().style;
    darkStyle.tint = FieldTestBlack;
    darkStyle.mergeDistance = FieldGroupMerge;
    Array<uint8> joined(allocator);
    list.Clear();
    if (!AddFieldGray(list) ||
        !member(GroupCircleLeft, circle.Value(), GroupShapeSize, darkStyle) ||
        !member(GroupBoxLeft, {}, GroupShapeSize, darkStyle) || !draw(joined)) {
        return GlassFieldRenderFailed;
    }

    if (batch.Glass().Size() != 1 ||
        FieldChannel(joined, FieldGapX, FieldGapY, 0) > FieldDarkLimit) {
        Log::Error(LogUiDemo,
                   "Glass field: the field circle and the box are not joined ({Draws} draws, gap "
                   "{Gap})",
                   batch.Glass().Size(), FieldChannel(joined, FieldGapX, FieldGapY, 0));
        return GlassFieldNotJoined;
    }

    // 4. 거리장 페이지가 다른 두 멤버는 명령 둘이다(그리지 않고 batch만 본다).
    GlassStyle bare = FieldRefraction().style;
    bare.bezelWidth = 0.0f;
    bare.rimWidth = 0.0f;
    bare.mergeDistance = 0.0f;
    const uint64 splits = batch.GlassFieldPageSplits();
    list.Clear();
    if (!member(0.0f, circle.Value(), FirstPageSize, bare) ||
        !member(FirstPageSize, circle.Value(), SecondPageSize, bare) || !batch.Build(list)) {
        return GlassFieldRenderFailed;
    }

    if (batch.Glass().Size() != 2 || batch.GlassFieldPageSplits() != splits + 1) {
        Log::Error(LogUiDemo,
                   "Glass field: members on two distance field pages were not split ({Draws} "
                   "draws, {Splits} splits)",
                   batch.Glass().Size(), batch.GlassFieldPageSplits() - splits);
        return GlassFieldPagesMerged;
    }

    return 0;
}

} // namespace rocks::ui
