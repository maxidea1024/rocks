#include <Renderer/PolyteCullReference.h>

#include "PolyteAttachmentReference.h"
#include "PolyteReferenceTransform.h"
#include "PolyteSkinReference.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Platform/PlatformMath.h>
#include <Shared/GpuSceneLayout.h>
#include <Shared/InstanceGroupLayout.h>
#include <Shared/PolyteCullLayout.h>
#include <Shared/PolyteLayout.h>

namespace rocks::render {

namespace polyte_reference {

namespace layout = polyte_layout;
using platform::PlatformMath;

// 셰이더(PolyteCull.rsh)의 같은 이름과 같은 값이다.
constexpr double InteriorScale = 1.0 - 1.0 / 1024.0;
constexpr double MinAxisScale = 1.0e-20;

PolyteCullAnswer Both(PolyteCullAnswer a, PolyteCullAnswer b) noexcept {
    return a < b ? a : b;
}

PolyteCullAnswer Either(PolyteCullAnswer a, PolyteCullAnswer b) noexcept {
    return a < b ? b : a;
}

PolyteCullAnswer Opposite(PolyteCullAnswer answer) noexcept {
    return answer == PolyteCullAnswer::Maybe ? PolyteCullAnswer::Maybe
           : answer == PolyteCullAnswer::Yes ? PolyteCullAnswer::No
                                             : PolyteCullAnswer::Yes;
}

// 느슨하게 보아도 거짓이면 No, 엄격하게 보아도 참이면 Yes다.
PolyteCullAnswer AnswerOf(bool loose, bool strict) noexcept {
    return strict ? PolyteCullAnswer::Yes : loose ? PolyteCullAnswer::Maybe : PolyteCullAnswer::No;
}

// a > b다. slack은 두 값의 차이에 있을 수 있는 오차다.
PolyteCullAnswer Greater(double a, double b, double slack) noexcept {
    return AnswerOf(a - b > -slack, a - b > slack);
}

// 음이 아닌 두 값의 a > b다. b는 무한대일 수 있다.
PolyteCullAnswer GreaterScaled(double a, double b, double tolerance) noexcept {
    return AnswerOf(a * (1.0 + tolerance) > b * (1.0 - tolerance),
                    a * (1.0 - tolerance) > b * (1.0 + tolerance));
}

double HalfOf(uint32 bits) noexcept {
    return PlatformMath::HalfToFloat(static_cast<uint16>(bits & 0xFFFFu));
}

float FloatOf(uint32 bits) noexcept {
    return platform::BitCast<float>(bits);
}

// value 이상의 가장 작은 fp16 값이다(HzbOcclusion.rsh HzbRoundUpF16).
double RoundUpHalf(double value) noexcept {
    if (!(value > 0.0)) {
        return 0.0;
    }

    // 정규 범위에서는 유효 자리가 11 bit이고, 그 아래에서는 간격이 2^-24다.
    double step = 1.0 / 16777216.0;
    for (double top = 6.103515625e-05; top * 2.0 <= value; top *= 2.0) {
        step *= 2.0;
    }

    return PlatformMath::Ceil(value / step) * step;
}

struct Object {
    Transform transform;
    Vec3d axisScale;
    double smallestAxis = 0.0;
    double largestAxis = 0.0;
    double worldPad = 0.0;
};

struct BoxAnswer {
    PolyteCullAnswer visible = PolyteCullAnswer::No;
    PolyteCullAnswer crossesNear = PolyteCullAnswer::No;
};

struct Projected {
    double scale = 0.0;
    // 구가 가까운 평면 앞으로 나왔는지가 갈리는 자리다.
    bool uncertain = false;
};

Object LoadObject(const shader::ShaderFloat4* entry) noexcept {
    Object object;
    object.transform = LoadTransform(entry);
    const Vec3d& x = object.transform.columns[0];
    const Vec3d& y = object.transform.columns[1];
    const Vec3d& z = object.transform.columns[2];
    object.axisScale = Vec3d(PlatformMath::Sqrt(x.x * x.x + y.x * y.x + z.x * z.x),
                             PlatformMath::Sqrt(x.y * x.y + y.y * y.y + z.y * z.y),
                             PlatformMath::Sqrt(x.z * x.z + y.z * y.z + z.z * z.z));
    object.smallestAxis =
        math::Max(math::Min(object.axisScale.x, math::Min(object.axisScale.y, object.axisScale.z)),
                  MinAxisScale);
    object.largestAxis =
        math::Max(object.axisScale.x, math::Max(object.axisScale.y, object.axisScale.z));
    object.worldPad = entry[GpuSceneBoundsPadFloat4].x;
    return object;
}

// 본 목록의 index번째 본이다. word마다 둘이다.
uint32 ListedBone(const uint32* list, uint32 index) noexcept {
    return list[index / layout::PolyteBonesPerWord] >>
               (index % layout::PolyteBonesPerWord * layout::PolyteBoneListShift) &
           layout::PolyteBoneListMask;
}

class Selector {
public:
    // requests가 있으면 cluster 대신 page 요청을 고른다.
    Selector(const PolyteCullReferenceInputs& inputs, Array<PolyteCullChoice>& out,
             Array<PolyteCullAnswer>* requests) noexcept
        : inputs_(inputs), out_(out), requests_(requests), stack_(out.GetAllocator()) {
    }

    Result<void> Run(const PolyteCullCandidate& candidate) noexcept;

private:
    struct Visit {
        uint32 node = 0;
        uint32 level = 0;
        PolyteCullAnswer answer = PolyteCullAnswer::No;
        uint32 attachment = 0;
    };

    // pixels는 거리 1 cm에 있는 1 cm의 픽셀 수다.
    double HardwareScale(double pixels) const noexcept;
    Result<void> VisitSlot(const Visit& visit, uint32 slot) noexcept;
    Result<void> VisitCluster(uint32 place, uint32 attachment, const AttachmentReference& placed,
                              PolyteCullAnswer answer) noexcept;
    Result<void> RequestPages(uint32 range, PolyteCullAnswer answer) noexcept;
    Projected ProjectSphere(const Vec3d& center, double radius) const noexcept;
    // 메시 local 상자를 휘어 본다. TestBentBox는 이미 휜 상자를 본다.
    BoxAnswer TestBox(Box box) const noexcept;
    BoxAnswer TestBentBox(const Box& box) const noexcept;
    PolyteCullAnswer InRange(const shader::ShaderFloat4& limits,
                             const Vec3d& boundsCenter) const noexcept;
    PolyteCullAnswer CoversPixel(const Vec3d& low, const Vec3d& high) const noexcept;

    const PolyteCullReferenceInputs& inputs_;
    Array<PolyteCullChoice>& out_;
    Array<PolyteCullAnswer>* requests_;
    Array<Visit> stack_;
    // 지금 후보의 것이다.
    PolyteCullCandidate candidate_;
    const PolyteCullView* view_ = nullptr;
    const shader::ShaderFloat4* row_ = nullptr;
    Object object_;
    SkinPose pose_;
    Box whole_;
    SplineMeshReference bend_;
    bool always_ = false;
    bool ortho_ = false;
    double lodScale_ = 0.0;
    double hardwareScale_ = 0.0;
};

// 렌더러의 PolyteHardwareScale(PolyteCullView.cpp)과 같은 규칙이다.
double Selector::HardwareScale(double pixels) const noexcept {
    constexpr double Always = 1.0e20;
    if (view_->raster == PolyteRasterMode::Software) {
        return 0.0;
    }

    return view_->raster == PolyteRasterMode::Hardware || !inputs_.settings.computeRaster
               ? Always
               : pixels / inputs_.settings.minPixelsPerEdgeHardware;
}

Result<void> Selector::Run(const PolyteCullCandidate& candidate) noexcept {
    const usize entry = usize{candidate.row & layout::PolyteRowMask} * GpuSceneInstanceFloat4Count;
    if (candidate.view >= inputs_.views.Size() ||
        entry + GpuSceneInstanceFloat4Count > inputs_.scene.Size()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    candidate_ = candidate;
    view_ = &inputs_.views[candidate.view];
    always_ = (candidate.row & layout::PolyteAlwaysVisible) != 0;
    ortho_ = view_->current.viewToClip[3][3] >= 1.0f;
    const double pixels = 0.5 * double{view_->current.viewToClip[1][1]} * view_->current.viewSize.y;
    lodScale_ =
        pixels * double{inputs_.settings.streamingQuality} / inputs_.settings.maxPixelsPerEdge;
    hardwareScale_ = HardwareScale(pixels);
    const shader::ShaderFloat4* row = &inputs_.scene[entry];
    row_ = row;
    auto bend = LoadBend(row, inputs_.instanceCustomData);
    if (!bend) {
        return Result<void>::Failure(bend.Error());
    }

    bend_ = bend.Value();
    object_ = LoadObject(row);
    object_.smallestAxis = math::Max(object_.smallestAxis * bend_.ErrorScale(), MinAxisScale);
    const uint32 mesh = static_cast<uint32>(row[GpuSceneWorldOffsetFloat4].z);
    if (mesh == 0) {
        return Result<void>::Success();
    }

    if (mesh > inputs_.tables.meshes.Size()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    auto pose = SkinPose::Open(row, inputs_.skin);
    if (!pose) {
        return Result<void>::Failure(pose.Error());
    }

    pose_ = pose.Value();
    whole_ = Box{Load(row[GpuSceneBoundsCenterFloat4]), Load(row[GpuSceneBoundsExtentFloat4])};
    const shader::ShaderUint4& meshRow = inputs_.tables.meshes[mesh - 1];
    PolyteCullAnswer rootAnswer = TestBentBox(whole_).visible;
    // 음수는 스플라인 메시의 값 자리다(Docs/Design/Renderer 56.3절). 묶음이 아니다.
    const uint32 group = static_cast<uint32>(math::Max(row[GpuSceneBoundsExtentFloat4].w, 0.0f));
    if (group != 0) {
        const usize values = usize{group - 1} * InstanceGroupFloat4Count;
        if (values + InstanceGroupFloat4Count > inputs_.instanceGroups.Size()) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        rootAnswer =
            Both(rootAnswer, InRange(inputs_.instanceGroups[values + InstanceGroupDistanceFloat4],
                                     whole_.center));
    }

    if (meshRow.y == 0 || rootAnswer == PolyteCullAnswer::No) {
        return Result<void>::Success();
    }

    auto pushed = stack_.TryPushBack(Visit{meshRow.x, 1, rootAnswer});
    while (pushed && !stack_.IsEmpty()) {
        const Visit visit = stack_.Last();
        (void)stack_.TryPopBack();
        const usize end = (usize{visit.node} + 1) * layout::PolyteNodeWords;
        if (visit.level > meshRow.y || end > inputs_.tables.hierarchy.Size()) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        for (uint32 slot = 0; pushed && slot < layout::PolyteNodeChildren; ++slot) {
            pushed = VisitSlot(visit, slot);
        }
    }

    return pushed;
}

Result<void> Selector::VisitSlot(const Visit& visit, uint32 slot) noexcept {
    const uint32* words =
        inputs_.tables.hierarchy.Data() + usize{visit.node} * layout::PolyteNodeWords;
    const uint32* sphere = words + layout::PolyteNodeLodSphere + usize{slot} * 4;
    const uint32* center = words + layout::PolyteNodeBoxCenter + usize{slot} * 4;
    const uint32* extent = words + layout::PolyteNodeBoxExtent + usize{slot} * 4;
    const uint32 info =
        words[layout::PolyteNodeChildInfo + slot * layout::PolyteNodeChildInfoWords + 1];
    const bool interior = (info & layout::PolyteNodeInterior) != 0;
    // 문은 안쪽 칸이지만 그 묶음의 page와 오차를 갖는 잎처럼 본다(11.4절).
    const bool grouped = !interior || (info & layout::PolyteNodeGate) != 0;
    const bool loaded = extent[3] != layout::PolyteNodeNotLoaded;
    if (info == 0 || (!loaded && requests_ == nullptr)) {
        return Result<void>::Success();
    }

    const auto opened =
        AttachmentReference::Open(row_, inputs_.tables.attachments, visit.attachment);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    const AttachmentReference& placed = opened.Value();
    const Projected projected = ProjectSphere(
        placed.Point(Vec3d(FloatOf(sphere[0]), FloatOf(sphere[1]), FloatOf(sphere[2]))),
        FloatOf(sphere[3]) * placed.Stretch());
    const double threshold =
        lodScale_ * object_.smallestAxis * HalfOf(center[3] >> 16) * placed.Stretch();
    const PolyteCullAnswer coarse = GreaterScaled(projected.scale * (grouped ? 1.0 : InteriorScale),
                                                  threshold, inputs_.relativeTolerance);
    const PolyteCullAnswer detailed =
        projected.uncertain ? PolyteCullAnswer::Maybe : Opposite(coarse);
    const uint32 bones =
        words[layout::PolyteNodeChildInfo + slot * layout::PolyteNodeChildInfoWords + 2];
    const uint32 boneCount = bones >> layout::PolyteNodeBoneCountShift;
    const usize bonePlace = bones & layout::PolyteNodeBonePlaceMask;
    if (bonePlace + (boneCount + layout::PolyteBonesPerWord - 1) / layout::PolyteBonesPerWord >
        inputs_.tables.hierarchy.Size()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const Box bind{Vec3d(FloatOf(center[0]), FloatOf(center[1]), FloatOf(center[2])),
                   Vec3d(FloatOf(extent[0]), FloatOf(extent[1]), FloatOf(extent[2]))};
    const auto posed =
        placed.IsPlaced()
            ? placed.Move(bind, pose_)
            : pose_.Move(bind, whole_, boneCount, [&](uint32 index) noexcept {
                  return ListedBone(inputs_.tables.hierarchy.Data() + bonePlace, index);
              });
    if (!posed) {
        return Result<void>::Failure(posed.Error());
    }

    const BoxAnswer box = TestBox(posed.Value().box);
    const PolyteCullAnswer answer = Both(visit.answer, Both(detailed, box.visible));
    if (answer == PolyteCullAnswer::No) {
        return Result<void>::Success();
    }

    if (requests_ != nullptr && grouped) {
        auto requested = RequestPages(
            words[layout::PolyteNodeChildInfo + slot * layout::PolyteNodeChildInfoWords], answer);
        if (!requested || !interior || !loaded) {
            return requested;
        }
    }

    if (interior) {
        // 붙임 칸이면 그 아래가 모두 그 붙임이다.
        const uint32 own =
            words[layout::PolyteNodeChildInfo + slot * layout::PolyteNodeChildInfoWords + 3];
        return stack_.TryPushBack(
            Visit{extent[3], visit.level + 1, answer, own != 0 ? own : visit.attachment});
    }

    const uint32 count = info & layout::PolyteNodeClusterCountMask;
    auto visited = Result<void>::Success();
    for (uint32 index = 0; visited && index < count; ++index) {
        visited = VisitCluster(extent[3] + index, visit.attachment, placed, answer);
    }

    return visited;
}

Result<void> Selector::RequestPages(uint32 range, PolyteCullAnswer answer) noexcept {
    const uint32 first = range & layout::PolyteNodeRequestMask;
    const uint32 count = range >> layout::PolyteNodeRequestCountShift;
    if (usize{first} + count > requests_->Size()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    for (uint32 index = 0; index < count; ++index) {
        PolyteCullAnswer& current = (*requests_)[first + index];
        current = Either(current, answer);
    }

    return Result<void>::Success();
}

Result<void> Selector::VisitCluster(uint32 place, uint32 attachment,
                                    const AttachmentReference& placed,
                                    PolyteCullAnswer answer) noexcept {
    const uint32 unit = place >> layout::PolytePlaceUnitShift;
    const uint32 cluster = place & layout::PolytePlaceClusterBits;
    const usize header = usize{unit} * layout::PolyteRootPageWords + layout::PolytePageHeaderWords +
                         usize{cluster} * layout::PolyteClusterWords;
    const usize leafWord = usize{unit} * layout::PolyteLeafUnitWords + cluster / 32;
    if (header + layout::PolyteClusterWords > inputs_.tables.pages.Size() ||
        leafWord >= inputs_.tables.leaves.Size()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const uint32* words = inputs_.tables.pages.Data() + header;
    const uint32* sphere = words + layout::PolyteClusterLodSphere;
    const uint32* center = words + layout::PolyteClusterBoxCenter;
    const uint32* extent = words + layout::PolyteClusterBoxExtent;
    const Projected projected = ProjectSphere(
        placed.Point(Vec3d(FloatOf(sphere[0]), FloatOf(sphere[1]), FloatOf(sphere[2]))),
        FloatOf(sphere[3]) * placed.Stretch());
    const double threshold =
        lodScale_ * object_.smallestAxis * HalfOf(center[3]) * placed.Stretch();
    const bool leaf = (inputs_.tables.leaves[leafWord] >> (cluster % 32) & 1u) != 0;
    PolyteCullAnswer fine = GreaterScaled(projected.scale, threshold, inputs_.relativeTolerance);
    fine = projected.uncertain ? PolyteCullAnswer::Maybe : fine;
    fine = leaf ? PolyteCullAnswer::Yes : fine;
    const uint32 skin = words[layout::PolyteClusterFlagsWord];
    const bool influenced =
        (skin >> layout::PolyteInfluenceCountShift & layout::PolyteInfluenceCountMask) != 0;
    const uint32 boneCount =
        words[layout::PolyteClusterTriangleWord] >> layout::PolyteBoneCountShift;
    const usize list = usize{unit} * layout::PolyteRootPageWords +
                       (skin >> layout::PolyteSkinPlaceShift & layout::PolyteOffsetMask);
    if (influenced &&
        list + (boneCount + layout::PolyteBonesPerWord - 1) / layout::PolyteBonesPerWord >
            inputs_.tables.pages.Size()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const Box bind{Vec3d(FloatOf(center[0]), FloatOf(center[1]), FloatOf(center[2])),
                   Vec3d(FloatOf(extent[0]), FloatOf(extent[1]), FloatOf(extent[2]))};
    const auto posed = placed.IsPlaced()
                           ? placed.Move(bind, pose_)
                           : (influenced ? pose_ : SkinPose{})
                                 .Move(bind, whole_, boneCount, [&](uint32 index) noexcept {
                                     return ListedBone(inputs_.tables.pages.Data() + list, index);
                                 });
    if (!posed) {
        return Result<void>::Failure(posed.Error());
    }

    const BoxAnswer box = TestBox(posed.Value().box);
    PolyteCullChoice choice;
    choice.row = candidate_.row;
    choice.view = candidate_.view;
    choice.cluster = place;
    choice.attachment = attachment;
    choice.chosen = Both(answer, Both(fine, box.visible));
    const double edge = object_.largestAxis * bend_.MaxStretch() *
                        (HalfOf(center[3] >> 16) * posed.Value().stretch + posed.Value().spread) *
                        hardwareScale_;
    PolyteCullAnswer large = GreaterScaled(edge, projected.scale, inputs_.relativeTolerance);
    large = projected.uncertain ? PolyteCullAnswer::Maybe : large;
    choice.hardware = Either(box.crossesNear, large);
    return choice.chosen == PolyteCullAnswer::No ? Result<void>::Success()
                                                 : out_.TryPushBack(choice);
}

// PolyteInstanceCull.rsf PolyteInstanceInRange다.
PolyteCullAnswer Selector::InRange(const shader::ShaderFloat4& limits,
                                   const Vec3d& boundsCenter) const noexcept {
    const double least = limits.z;
    const double most = limits.w;
    if (view_->cullCameraCount == 0 || (least <= 0.0 && most <= 0.0)) {
        return PolyteCullAnswer::Yes;
    }

    const Vec3d center = Translate(object_.transform, view_->current, boundsCenter);
    PolyteCullAnswer answer = PolyteCullAnswer::No;
    for (uint32 index = 0; index < view_->cullCameraCount; ++index) {
        const Vec3d camera = Load(view_->cullCameras[index]);
        const Vec3d offset = center - camera;
        const double distanceSquared = Dot(offset, offset);
        // float 뺄셈의 오차는 두 값의 크기에 비례한다.
        const double reach = center.Length() + camera.Length();
        const double slack =
            inputs_.relativeTolerance * (distanceSquared + 2.0 * offset.Length() * reach);
        const PolyteCullAnswer farEnough =
            least > 0.0 ? Opposite(Greater(least, distanceSquared, slack)) : PolyteCullAnswer::Yes;
        const PolyteCullAnswer nearEnough =
            most > 0.0 ? Opposite(Greater(distanceSquared, most, slack)) : PolyteCullAnswer::Yes;
        answer = Either(answer, Both(farEnough, nearEnough));
    }

    return answer;
}

// PolyteCull.rsh PolyteProjectedScale이다. 받는 것은 휘기 전의 구다.
Projected Selector::ProjectSphere(const Vec3d& local, double localRadius) const noexcept {
    if (ortho_) {
        return Projected{1.0, false};
    }

    const Vec3d center = Translate(object_.transform, view_->current, bend_.DeformPoint(local));
    const double radius = localRadius * bend_.MaxStretch() * object_.largestAxis;
    const double nearest = view_->nearPlane;
    const double distanceSquared = Dot(center, center);
    const double z = Dot(Load(view_->forward), center);
    const double x = PlatformMath::Sqrt(math::Max(distanceSquared - z * z, 0.0));
    const double tangentSquared = distanceSquared - radius * radius;
    const double tangent = PlatformMath::Sqrt(math::Max(tangentSquared, 0.0));
    double cosine = (tangent * z - radius * x) / math::Max(distanceSquared, 1.0e-20);
    if (tangentSquared < 0.0 || cosine * tangent < nearest) {
        const double height = nearest - z;
        const double edge =
            x + PlatformMath::Sqrt(math::Max(radius * radius - height * height, 0.0));
        cosine = nearest / PlatformMath::Sqrt(edge * edge + nearest * nearest);
    }

    const double slack = inputs_.relativeTolerance * (math::Abs(z) + radius + nearest);
    Projected result;
    result.uncertain = math::Abs(z + radius - nearest) < slack;
    result.scale = z + radius > nearest ? math::Max(z - radius, nearest) * cosine : 0.0;
    return result;
}

// HzbOcclusion.rsh HzbRectOf의 coversPixel이다.
PolyteCullAnswer Selector::CoversPixel(const Vec3d& low, const Vec3d& high) const noexcept {
    const auto covers = [](double least, double most, int32 size, double slack) noexcept {
        const double first = math::Clamp(least, 0.0, 1.0) * size + 0.5 - slack;
        const double last = math::Clamp(most, 0.0, 1.0) * size - 0.5 + slack;
        // 셰이더의 int 변환은 0쪽으로 버린다.
        return math::Min(static_cast<int32>(last), size - 1) >=
               math::Max(static_cast<int32>(first), 0);
    };
    const IntVec2 size = view_->current.viewSize;
    const auto both = [&](double slack) noexcept {
        // 화면의 y는 아래로 간다.
        return covers(low.x * 0.5 + 0.5, high.x * 0.5 + 0.5, size.x, slack) &&
               covers(high.y * -0.5 + 0.5, low.y * -0.5 + 0.5, size.y, slack);
    };
    return AnswerOf(both(inputs_.pixelTolerance), both(-inputs_.pixelTolerance));
}

BoxAnswer Selector::TestBox(Box box) const noexcept {
    bend_.BendBox(box.center, box.extent);
    return TestBentBox(box);
}

// PolyteCull.rsh TestPolyteBox다. 가림은 화면 전체가 같은 깊이다.
BoxAnswer Selector::TestBentBox(const Box& box) const noexcept {
    if (always_) {
        return BoxAnswer{PolyteCullAnswer::Yes, PolyteCullAnswer::Yes};
    }

    const auto pad = [this](double axis) noexcept {
        return axis > 0.0 ? object_.worldPad / axis : 0.0;
    };
    const Vec3d extent = box.extent + Vec3d(pad(object_.axisScale.x), pad(object_.axisScale.y),
                                            pad(object_.axisScale.z));
    double minW = 1.0e30;
    double maxW = -1.0e30;
    double magnitude = 0.0;
    double sides[4] = {1.0e30, 1.0e30, 1.0e30, 1.0e30};
    Vec3d low(1.0, 1.0, 1.0e30);
    Vec3d high(-1.0, -1.0, -1.0e30);
    for (uint32 corner = 0; corner < 8; ++corner) {
        const Vec3d local = box.center + Vec3d((corner & 1) != 0 ? extent.x : -extent.x,
                                               (corner & 2) != 0 ? extent.y : -extent.y,
                                               (corner & 4) != 0 ? extent.z : -extent.z);
        const ClipPosition clip =
            ToClip(view_->current, Translate(object_.transform, view_->current, local));
        minW = math::Min(minW, clip.w);
        maxW = math::Max(maxW, clip.w);
        magnitude = math::Max(magnitude, math::Abs(clip.x) + math::Abs(clip.y) + math::Abs(clip.w));
        const double outward[4] = {clip.x, clip.y, -clip.x, -clip.y};
        for (uint32 side = 0; side < 4; ++side) {
            sides[side] = math::Min(sides[side], outward[side] - clip.w);
        }

        const Vec3d ndc(clip.x / clip.w, clip.y / clip.w, clip.z / clip.w);
        low = Vec3d(math::Min(low.x, ndc.x), math::Min(low.y, ndc.y), math::Min(low.z, ndc.z));
        high = Vec3d(math::Max(high.x, ndc.x), math::Max(high.y, ndc.y), math::Max(high.z, ndc.z));
    }

    const double tolerance = inputs_.relativeTolerance;
    const double slack = tolerance * magnitude;
    const bool nearClip = view_->nearClip || !ortho_;
    BoxAnswer result;
    PolyteCullAnswer between = PolyteCullAnswer::Yes;
    if (ortho_) {
        result.crossesNear = nearClip ? Greater(high.z, 1.0, tolerance) : PolyteCullAnswer::No;
        between = Greater(high.z, 0.0, tolerance);
        between = nearClip ? Both(between, Greater(1.0, low.z, tolerance)) : between;
    } else {
        const double scale = view_->current.viewToClip[2][2];
        const double offset = view_->current.viewToClip[3][2];
        const double minZ = maxW * scale + offset;
        const double maxZ = minW * scale + offset;
        const double depthSlack = tolerance * (math::Abs(minW * scale) + math::Abs(offset));
        result.crossesNear = Opposite(Greater(minW, maxZ, slack));
        between = Both(Greater(maxW, minZ, slack), Greater(maxZ, 0.0, depthSlack));
        if (minW <= 0.0 && maxW > 0.0) {
            low = Vec3d(-1.0, -1.0, -1.0);
            high = Vec3d(1.0, 1.0, 1.0);
        } else {
            low.z = minZ / maxW;
            high.z = maxZ / minW;
        }
    }

    result.visible = Both(between, CoversPixel(low, high));
    for (const double side : sides) {
        result.visible = Both(result.visible, Opposite(Greater(side, 0.0, slack)));
    }

    if (inputs_.occluderDepth > 0.0f) {
        const double occluder = inputs_.occluderDepth;
        const PolyteCullAnswer inFront =
            AnswerOf(RoundUpHalf(high.z * (1.0 + tolerance)) >= occluder,
                     RoundUpHalf(high.z * (1.0 - tolerance)) >= occluder);
        result.visible = Both(result.visible, Either(result.crossesNear, inFront));
    }

    return result;
}

} // namespace polyte_reference

Result<void> SelectPolyteClusters(const PolyteCullReferenceInputs& inputs,
                                  Array<PolyteCullChoice>& out) noexcept {
    polyte_reference::Selector selector(inputs, out, nullptr);
    for (const PolyteCullCandidate& candidate : inputs.candidates) {
        if (auto selected = selector.Run(candidate); !selected) {
            return selected;
        }
    }

    return Result<void>::Success();
}

Result<void> SelectPolytePageRequests(const PolyteCullReferenceInputs& inputs,
                                      Array<PolyteCullAnswer>& answers) noexcept {
    Array<PolyteCullChoice> unused(answers.GetAllocator());
    polyte_reference::Selector selector(inputs, unused, &answers);
    for (const PolyteCullCandidate& candidate : inputs.candidates) {
        if (auto selected = selector.Run(candidate); !selected) {
            return selected;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::render
