#include "ResidencyTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/RandomStream.h>
#include <Task/WorkerScheduler.h>

using namespace rocks;
// 무작위 장면에서 상주 계획을 기준 모형과 견주고, 나눠 계산한 결과가 한 번에 계산한 결과와 같은지
// 본다 (Docs/Design/TextureStreaming 4.8·4.10절, 10절 TX02).
namespace texture_streaming_reference_tests_file {

using namespace rocks::streaming;
using namespace rocks::streaming::residency_test;

namespace {

constexpr usize TextureCount = 60;
constexpr usize UseCount = 400;
constexpr usize ViewCount = 3;
// 앞의 몇 개는 크기를 정하지 않는 기록만 갖고, 뒤의 몇 개는 기록이 없다.
constexpr uint32 UnsizedTextures = 8;
constexpr uint32 UnusedTextures = 8;
// 관찰 지점은 앞의 두 World에만 있다. 셋째 World의 기록은 크기를 끝내 모른다.
constexpr uint32 ViewedWorlds = 2;

struct SceneTexture {
    StreamingTextureDesc desc;
    uint32 resident = 0;
    uint32 requested = 0;
};

// 기준 모형이 기록마다 적어 두는 것이다. 단위는 계획과 같지만 따로 계산한다.
struct UseHistory {
    bool everSeen = false;
    uint64 framesSinceSeen = 0;
    bool measured = false;
    bool expiring = false;
    double hidden = 0.0;
    double visible = 0.0;
};

struct SceneUse {
    TextureUseDesc desc;
    usize texture = 0;
    UseHistory history;
};

struct Scene {
    SceneTexture textures[TextureCount];
    SceneUse uses[UseCount];
    StreamingViewpoint views[ViewCount];
    usize viewCount = 0;
    uint32 elapsedFrames = 0;
    ResidencySettings settings;
    uint64 nonStreamingBytes = 0;
    uint64 fixedBytes = 0;
    uint64 deviceBytes = UnknownDeviceBytes;
};

TextureUseDesc RandomUse(RandomStream& random, bool unsized) noexcept {
    TextureUseDesc desc =
        UseAt(random.NextFloatInRange(-5000.0f, 5000.0f), random.NextFloatInRange(0.0f, 400.0f),
              random.NextFloatInRange(1.0f, 300.0f));
    desc.boundsMargin = random.NextBool() ? random.NextFloatInRange(0.0f, 200.0f) : 0.0f;
    desc.world =
        random.NextUInt32Below(16) == 0 ? ViewedWorlds : random.NextUInt32Below(ViewedWorlds);
    const uint32 kind = random.NextUInt32Below(24);
    if (unsized || kind == 2) {
        desc.kind = StreamingUseKind::Unsized;
    } else if (kind == 0) {
        desc = FixedUse(random.NextFloatInRange(0.0f, 2048.0f));
    } else if (kind == 1) {
        desc.kind = StreamingUseKind::FullMips;
    }

    desc.loadFully = random.NextUInt32Below(24) == 0;
    return desc;
}

// 다음 계산의 관찰 지점과 지난 프레임 수를 새로 고른다. 관찰 지점이 하나도 없을 때도 있다.
void MoveViews(Scene& scene, RandomStream& random) noexcept {
    scene.viewCount = random.NextUInt32Below(static_cast<uint32>(ViewCount) + 1);
    for (StreamingViewpoint& view : scene.views) {
        view =
            ViewAt(random.NextFloatInRange(-5000.0f, 5000.0f),
                   random.NextFloatInRange(640.0f, 3840.0f), random.NextFloatInRange(0.5f, 4.0f));
        view.world = random.NextUInt32Below(ViewedWorlds);
        view.frustum.planeCount = random.NextUInt32Below(4);
        for (uint32 plane = 0; plane < view.frustum.planeCount; ++plane) {
            // 물체가 x축을 따라 있으므로 x 쪽으로 기운 평면이 고르게 가른다.
            const Vector3<double> direction(random.NextFloatInRange(-3.0f, 3.0f),
                                            random.NextFloatInRange(-1.0f, 1.0f),
                                            random.NextFloatInRange(-1.0f, 1.0f));
            auto made =
                Plane<double>::TryMake(direction, random.NextFloatInRange(-6000.0f, 1500.0f));
            REQUIRE(made);
            view.frustum.planes[plane] = made.Value();
        }
    }

    constexpr uint32 Elapsed[] = {0, 1, 5, 15, 30, 31};
    const uint32 pick = random.NextUInt32Below(8);
    scene.elapsedFrames = pick < 6 ? Elapsed[pick] : random.NextUInt32Below(9000);
}

void MakeScene(Scene& scene, uint64 seed) noexcept {
    RandomStream random(seed);
    for (SceneTexture& texture : scene.textures) {
        const uint32 mips = 6 + random.NextUInt32Below(8);
        const uint32 tail = 1 + random.NextUInt32Below(5);
        StreamingTextureDesc desc = SquareTexture(mips, tail, 1 + random.NextUInt32Below(4));
        if (random.NextBool()) {
            // 장치가 64 KiB 단위로 할당한 크기다. 작은 mip 수들의 크기가 같아진다.
            for (uint64& bytes : desc.mipBytes) {
                bytes = (bytes + 65535) / 65536 * 65536;
            }
        }

        desc.assetScale = random.NextBool() ? 0.71f : 1.0f;
        desc.streamedMips = random.NextUInt32Below(4) == 0 ? 3 : -1;
        desc.mipBias = random.NextUInt32Below(5) == 0 ? 1 : 0;
        desc.cinematicMips = random.NextUInt32Below(6) == 0 ? 1 : 0;
        desc.groupMaxMips = random.NextUInt32Below(5) == 0 ? 1 + random.NextUInt32Below(12) : 0;
        desc.globalMipBias = random.NextUInt32Below(6) == 0 ? 1 : 0;
        desc.useCinematicMips = random.NextBool();
        desc.optionalMips = random.NextUInt32Below(4) == 0 ? 1 : 0;
        desc.optionalMipsAvailable = random.NextBool();
        desc.forceResident = random.NextUInt32Below(12) == 0;
        desc.terrain = random.NextUInt32Below(12) == 0;
        desc.hierarchicalLod = random.NextUInt32Below(12) == 0;
        desc.highPriority = random.NextUInt32Below(5) == 0;
        desc.lightmap = random.NextUInt32Below(8) == 0;
        desc.usedAnywhere = random.NextUInt32Below(12) == 0;
        desc.tieBreaker = random.NextUInt32Below(3);
        texture.desc = desc;
        texture.resident = tail + random.NextUInt32Below(mips - tail + 1);
        texture.requested = random.NextUInt32Below(3) == 0
                                ? tail + random.NextUInt32Below(mips - tail + 1)
                                : texture.resident;
    }

    for (SceneUse& use : scene.uses) {
        use.texture = random.NextUInt32Below(static_cast<uint32>(TextureCount) - UnusedTextures);
        use.desc = RandomUse(random, use.texture < UnsizedTextures);
    }

    MoveViews(scene, random);
    scene.settings = ResidencySettings{};
    scene.settings.poolBytes = (20ull + random.NextUInt32Below(300)) * Mebibyte;
    scene.settings.marginBytes = random.NextUInt32Below(5) * Mebibyte;
    scene.settings.temporaryBytes = (4ull + random.NextUInt32Below(60)) * Mebibyte;
    scene.settings.maxEffectiveScreenSize = random.NextBool() ? 2048.0f : 0.0f;
    // 0.5보다 작으면 숨은 텍스처가 양보한 mip이 둘 이상이 된다.
    constexpr float HiddenScales[] = {0.1f, 0.25f, 0.5f, 1.0f};
    scene.settings.hiddenScale = HiddenScales[random.NextUInt32Below(4)];
    scene.nonStreamingBytes = random.NextUInt32Below(20) * Mebibyte;
    scene.fixedBytes = random.NextUInt32Below(10) * Mebibyte;
    scene.settings.limitToDevice = random.NextBool();
    scene.deviceBytes = random.NextUInt32Below(3) == 0
                            ? UnknownDeviceBytes
                            : (10ull + random.NextUInt32Below(300)) * Mebibyte;
}

// ---- 기준 모형 ----
// 식을 문서에서 다시 옮긴 것이다. 빠르기는 생각하지 않는다.

constexpr double Everything = 1e300;

struct Model {
    uint32 minimum = 0;
    uint32 maximum = 0;
    uint32 visible = 0;
    uint32 hidden = 0;
    uint32 budgeted = 0;
    uint32 missing = 0;
    int32 retention = 0;
    int32 load = 0;
    bool full = false;
    bool low = false;
    bool unknown = false;
};

uint32 ModelMips(double size, const Model& model) noexcept {
    uint32 mips = 1;
    while (mips < model.maximum && static_cast<double>(1u << (mips - 1)) < size) {
        ++mips;
    }

    return math::Clamp(mips, model.minimum, model.maximum);
}

double ModelDistance(const StreamingViewpoint& view, const Box<double>& box) noexcept {
    const Vector3<double> nearest(math::Clamp(view.position.x, box.min.x, box.max.x),
                                  math::Clamp(view.position.y, box.min.y, box.max.y),
                                  math::Clamp(view.position.z, box.min.z, box.max.z));
    const Vector3<double> offset = view.position - nearest;
    return math::Max(1.0,
                     math::Sqrt(offset.x * offset.x + offset.y * offset.y + offset.z * offset.z));
}

// 여유만큼 키운 상자의 모서리 하나라도 안쪽에 있어야 그 평면을 지난다.
bool ModelSees(const StreamingViewpoint& view, const TextureUseDesc& desc) noexcept {
    const double margin = desc.boundsMargin;
    for (uint32 plane = 0; plane < view.frustum.planeCount; ++plane) {
        bool inside = false;
        for (uint32 corner = 0; corner < 8; ++corner) {
            const Vector3<double> point(
                (corner & 1) != 0 ? desc.bounds.max.x + margin : desc.bounds.min.x - margin,
                (corner & 2) != 0 ? desc.bounds.max.y + margin : desc.bounds.min.y - margin,
                (corner & 4) != 0 ? desc.bounds.max.z + margin : desc.bounds.min.z - margin);
            const Vector3<double> offset = point - view.position;
            const Plane<double>& side = view.frustum.planes[plane];
            inside = inside || offset.x * side.normal.x + offset.y * side.normal.y +
                                       offset.z * side.normal.z >=
                                   side.distance;
        }

        if (!inside) {
            return false;
        }
    }

    return true;
}

// 계산 한 번만큼 기록의 이력을 나아간다.
void StepHistory(const Scene& scene, SceneUse& use) noexcept {
    UseHistory& history = use.history;
    history.expiring = false;
    if (use.desc.kind == StreamingUseKind::FixedSize) {
        history = UseHistory{.everSeen = true,
                             .framesSinceSeen = 0,
                             .measured = true,
                             .expiring = false,
                             .hidden = use.desc.texelFactor,
                             .visible = use.desc.texelFactor};
        return;
    }

    bool watched = false;
    bool seen = false;
    double hidden = 0.0;
    double visible = 0.0;
    for (usize index = 0; index < scene.viewCount; ++index) {
        const StreamingViewpoint& view = scene.views[index];
        if (view.world != use.desc.world) {
            continue;
        }

        watched = true;
        seen = seen || ModelSees(view, use.desc);
        double width = view.sampleWidth;
        if (scene.settings.maxEffectiveScreenSize > 0.0f) {
            width = math::Min<double>(width, scene.settings.maxEffectiveScreenSize);
        }

        const double base =
            use.desc.texelFactor * width * 0.5 / ModelDistance(view, use.desc.bounds);
        hidden = math::Max(hidden, base * math::Min(view.boost, 1.5f));
        visible = math::Max(visible, base * view.boost);
    }

    if (!watched) {
        return;
    }

    history.measured = true;
    history.hidden = hidden;
    history.visible = visible;
    if (seen) {
        history.everSeen = true;
        history.framesSinceSeen = 0;
    } else {
        history.framesSinceSeen += scene.elapsedFrames;
        history.expiring = history.everSeen && history.framesSinceSeen <= 30;
    }
}

int32 ModelDecay(const Scene& scene, usize index) noexcept {
    int32 decay = 1;
    for (const SceneUse& use : scene.uses) {
        if (use.texture == index && use.history.everSeen) {
            const uint64 lost = math::Min<uint64>(use.history.framesSinceSeen / 60, 254);
            decay = math::Max(decay, 255 - static_cast<int32>(lost));
        }
    }

    return decay;
}

void PlanModel(const Scene& scene, usize index, Model& model) noexcept {
    const SceneTexture& texture = scene.textures[index];
    const StreamingTextureDesc& desc = texture.desc;
    const uint32 tail = desc.residentTailMips;
    const uint32 required = desc.mipCount - desc.optionalMips;
    uint32 bias = desc.mipBias;
    if (!desc.forceResident || !desc.useCinematicMips) {
        bias += desc.cinematicMips;
    }

    int64 maximum = static_cast<int64>(desc.mipCount) - bias;
    if (desc.groupMaxMips != 0 && maximum > desc.groupMaxMips) {
        maximum = desc.groupMaxMips;
    }

    maximum = math::Max(maximum, static_cast<int64>(tail)) - desc.globalMipBias;
    model.maximum = static_cast<uint32>(
        math::Clamp(maximum, static_cast<int64>(tail),
                    static_cast<int64>(desc.optionalMipsAvailable && texture.resident >= required
                                           ? desc.mipCount
                                           : required)));
    model.minimum = desc.streamedMips > 0
                        ? math::Clamp(desc.mipCount - static_cast<uint32>(desc.streamedMips), tail,
                                      model.maximum)
                        : tail;
    const double top = static_cast<double>(1u << (model.maximum - 1));

    // 크기를 재는 기록이다.
    double all = 0.0;
    double visible = 0.0;
    usize sizedUses = 0;
    bool wantsAll = desc.usedAnywhere;
    bool showsAll = desc.usedAnywhere;
    bool loadsFully = false;
    bool unknown = false;
    // 크기를 정하지 않는 기록이다.
    usize unsizedUses = 0;
    bool unsizedVisible = false;
    bool unsizedSeen = false;
    bool unsizedUnknown = false;
    for (const SceneUse& use : scene.uses) {
        if (use.texture != index) {
            continue;
        }

        const UseHistory& history = use.history;
        const bool seen = history.everSeen && history.framesSinceSeen <= 30;
        if (use.desc.kind == StreamingUseKind::Unsized) {
            ++unsizedUses;
            unsizedVisible = unsizedVisible || seen;
            unsizedSeen = unsizedSeen || history.everSeen;
            unsizedUnknown = unsizedUnknown || !history.measured;
            continue;
        }

        ++sizedUses;
        if (use.desc.kind == StreamingUseKind::FullMips) {
            wantsAll = true;
            showsAll = showsAll || seen;
            continue;
        }

        loadsFully =
            loadsFully || (use.desc.loadFully && use.desc.kind == StreamingUseKind::Distance);
        unknown = unknown || !history.measured;
        if (history.measured) {
            all = math::Max(all, history.hidden);
            visible = seen ? math::Max(visible, history.visible) : visible;
        }
    }

    model.low = math::Max(all, visible) > 0.0 &&
                math::Max(math::Max(all, visible), top) / top >= desc.assetScale * 2.0;
    all *= desc.assetScale;
    visible *= desc.assetScale;
    if (sizedUses == 0 && unsizedUses != 0) {
        all = unsizedSeen ? top : 0.0;
        visible = unsizedVisible ? top : 0.0;
        unknown = unsizedUnknown;
    }

    all = wantsAll ? math::Max(all, top) : all;
    visible = showsAll ? math::Max(visible, top) : visible;
    model.full = desc.forceResident || loadsFully;
    all = model.full ? Everything : all;
    model.visible = ModelMips(visible, model);
    bool wantsAllMips = false;
    for (const SceneUse& use : scene.uses) {
        wantsAllMips =
            wantsAllMips || (use.texture == index && use.desc.kind == StreamingUseKind::FullMips);
    }

    const bool scaled = !desc.terrain && !model.full && !model.low && !wantsAllMips;
    model.hidden = ModelMips(scaled ? all * scene.settings.hiddenScale : all, model);
    model.unknown = unknown;
    model.missing = scaled
                        ? math::Max(ModelMips(all, model), math::Max(model.visible, model.hidden)) -
                              math::Max(model.visible, model.hidden)
                        : 0;
    const uint32 held = math::Min(texture.requested, model.maximum);
    if (unknown && held > math::Max(model.visible, model.hidden)) {
        model.visible = held;
        model.missing = 0;
    }

    model.budgeted = math::Max(model.visible, model.hidden);
    const uint64 bytes = desc.BytesFor(model.budgeted);
    const bool huge = bytes >= 8 * Mebibyte && !desc.lightmap;
    const bool looked = visible > 0.0 || unknown;
    const bool seen = model.visible >= model.hidden && looked;
    const bool wanted = all > 0.0 || looked;
    model.retention = 0;
    model.retention += desc.terrain || model.full || (model.low && !huge) ? 2048 : 0;
    model.retention += seen ? 1024 : 0;
    model.retention += wanted && !huge ? 512 : 0;
    model.retention += desc.highPriority || (wanted && bytes <= 200 * 1024) ? 256 : 0;
    model.retention += seen ? 0 : ModelDecay(scene, index);
}

// 우선순위가 같을 때 left가 먼저인지다. desc의 값이 큰 것, 그다음 번호가 큰 것이 먼저다.
bool ModelWinsTie(const Scene& scene, usize left, usize right) noexcept {
    const uint64 leftBreaker = scene.textures[left].desc.tieBreaker;
    const uint64 rightBreaker = scene.textures[right].desc.tieBreaker;
    return leftBreaker != rightBreaker ? leftBreaker > rightBreaker : left > right;
}

// 유지 우선순위의 내림차순이다.
void SortModels(const Scene& scene, const Model (&models)[TextureCount],
                usize (&order)[TextureCount]) noexcept {
    for (usize at = 0; at < TextureCount; ++at) {
        order[at] = at;
    }

    for (usize at = 1; at < TextureCount; ++at) {
        for (usize back = at; back > 0; --back) {
            const usize left = order[back - 1];
            const usize right = order[back];
            const bool swap = models[left].retention < models[right].retention ||
                              (models[left].retention == models[right].retention &&
                               ModelWinsTie(scene, right, left));
            if (!swap) {
                break;
            }

            order[back - 1] = right;
            order[back] = left;
        }
    }
}

void BudgetModels(const Scene& scene, Model (&models)[TextureCount]) noexcept {
    const int64 margin = static_cast<int64>(scene.settings.marginBytes);
    const int64 pool = static_cast<int64>(scene.settings.poolBytes);
    int64 budget = math::Max<int64>(pool - static_cast<int64>(scene.nonStreamingBytes) - margin, 0);
    if (scene.deviceBytes != UnknownDeviceBytes) {
        const int64 left = math::Max<int64>(static_cast<int64>(scene.deviceBytes) - margin, 0);
        const int64 device = math::Min(left, pool);
        budget = scene.settings.limitToDevice ? device : math::Max(budget, device);
    }

    budget -= static_cast<int64>(scene.fixedBytes);
    const auto bytesOf = [&](usize index, uint32 mips) noexcept {
        return static_cast<int64>(scene.textures[index].desc.BytesFor(mips));
    };
    int64 total = 0;
    for (usize index = 0; index < TextureCount; ++index) {
        total += bytesOf(index, models[index].budgeted);
    }

    usize order[TextureCount];
    SortModels(scene, models, order);
    for (bool changed = true; changed && total > budget;) {
        changed = false;
        for (usize at = TextureCount; at > 0 && total > budget; --at) {
            const usize index = order[at - 1];
            Model& model = models[index];
            const StreamingTextureDesc& desc = scene.textures[index].desc;
            if (desc.terrain || desc.hierarchicalLod ||
                bytesOf(index, model.budgeted) == bytesOf(index, model.minimum)) {
                continue;
            }

            changed = true;
            if (model.missing > 0) {
                --model.missing;
            } else {
                const int64 before = bytesOf(index, model.budgeted);
                while (bytesOf(index, model.budgeted) == before) {
                    --model.budgeted;
                }

                total -= before - bytesOf(index, model.budgeted);
            }
        }
    }

    bool closed[TextureCount] = {};
    for (bool changed = true; changed && total < budget;) {
        changed = false;
        for (const usize index : order) {
            Model& model = models[index];
            if (closed[index] || total >= budget ||
                model.budgeted >= math::Min(scene.textures[index].resident, model.maximum)) {
                continue;
            }

            const int64 added = bytesOf(index, model.budgeted + 1) - bytesOf(index, model.budgeted);
            if (total + added > budget) {
                closed[index] = true;
                continue;
            }

            total += added;
            ++model.budgeted;
            changed = true;
        }
    }

    // 값이 없는 mip은 예산과 상관없이 가진다.
    for (usize index = 0; index < TextureCount; ++index) {
        Model& model = models[index];
        const uint32 ideal = math::Max(model.visible, model.hidden);
        const uint32 held = math::Min(scene.textures[index].resident, model.maximum);
        for (uint32 mips = model.budgeted + 1; mips <= math::Max(ideal, held); ++mips) {
            if (bytesOf(index, mips) == bytesOf(index, model.budgeted)) {
                model.budgeted = mips;
            }
        }
    }
}

// ---- 실행 ----

struct Handles {
    StreamingTextureHandle textures[TextureCount];
    TextureUseHandle uses[UseCount];
};

void Register(ResidencyPlanner& planner, const Scene& scene, Handles& handles) noexcept {
    REQUIRE(planner.SetSettings(scene.settings));
    for (usize index = 0; index < TextureCount; ++index) {
        const SceneTexture& texture = scene.textures[index];
        auto added = planner.AddTexture(texture.desc, texture.resident);
        REQUIRE(added);
        handles.textures[index] = added.Value();
        REQUIRE(planner.SetResidency(added.Value(), texture.resident, texture.requested));
    }

    for (usize index = 0; index < UseCount; ++index) {
        const SceneUse& use = scene.uses[index];
        auto added = planner.AddUse(handles.textures[use.texture], use.desc);
        REQUIRE(added);
        handles.uses[index] = added.Value();
    }
}

void RunScene(ResidencyPlanner& planner, const Scene& scene, WorkerScheduler* scheduler) noexcept {
    ResidencyInput input;
    input.viewpoints = Span<const StreamingViewpoint>(scene.views, scene.viewCount);
    input.elapsedFrames = scene.elapsedFrames;
    input.nonStreamingBytes = scene.nonStreamingBytes;
    input.fixedBytes = scene.fixedBytes;
    input.deviceBytes = scene.deviceBytes;
    REQUIRE(planner.Begin(input));
    while (planner.IsRunning()) {
        REQUIRE(planner.Advance(scheduler));
    }
}

bool SameRequests(Span<const MipTransferRequest> left,
                  Span<const MipTransferRequest> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!(left[index].texture == right[index].texture) ||
            left[index].residentMips != right[index].residentMips ||
            left[index].targetMips != right[index].targetMips ||
            left[index].priority != right[index].priority ||
            left[index].urgent != right[index].urgent ||
            left[index].revision != right[index].revision) {
            return false;
        }
    }

    return true;
}

bool SameResults(const ResidencyPlanner& left, const ResidencyPlanner& right,
                 const Handles& handles) noexcept {
    for (const StreamingTextureHandle texture : handles.textures) {
        auto first = left.FindResidency(texture);
        auto second = right.FindResidency(texture);
        if (!first || !second || first.Value().idealMips != second.Value().idealMips ||
            first.Value().budgetedMips != second.Value().budgetedMips ||
            first.Value().retentionPriority != second.Value().retentionPriority ||
            first.Value().loadPriority != second.Value().loadPriority) {
            return false;
        }
    }

    if (left.Cancellations().Size() != right.Cancellations().Size()) {
        return false;
    }

    for (usize index = 0; index < left.Cancellations().Size(); ++index) {
        if (!(left.Cancellations()[index] == right.Cancellations()[index])) {
            return false;
        }
    }

    return SameRequests(left.StreamIns(), right.StreamIns()) &&
           SameRequests(left.StreamOuts(), right.StreamOuts());
}

// 요청을 문서의 규칙으로 다시 만들어 견준다. models는 예산까지 나눈 것이다.
void CheckRequests(const ResidencyPlanner& planner, const Scene& scene, const Handles& handles,
                   Model (&models)[TextureCount]) noexcept {
    int64 inBytes = static_cast<int64>(scene.settings.temporaryBytes);
    int64 outBytes = inBytes;
    usize cancelled = 0;
    bool waits[TextureCount] = {};
    for (usize index = 0; index < TextureCount; ++index) {
        const SceneTexture& texture = scene.textures[index];
        Model& model = models[index];
        const uint32 target = model.budgeted;
        if (texture.requested != texture.resident) {
            const int64 bytes = static_cast<int64>(texture.desc.BytesFor(texture.requested));
            outBytes -= bytes;
            inBytes -= texture.requested > texture.resident ? bytes : 0;
            const bool tooMany =
                texture.requested > texture.resident && texture.requested > target + 1;
            const bool losesNeeded =
                texture.requested < texture.resident && texture.requested < target;
            if (tooMany || losesNeeded) {
                REQUIRE(cancelled < planner.Cancellations().Size());
                CHECK(planner.Cancellations()[cancelled] == handles.textures[index]);
                ++cancelled;
            }

            continue;
        }

        waits[index] = target != texture.resident;
        const bool seen = texture.resident < model.visible;
        const bool first = model.full || texture.desc.terrain || texture.desc.highPriority;
        if (target < texture.resident) {
            model.load = (first ? 0 : 1024) + (seen ? 0 : 512);
        } else {
            model.load = seen ? 1024 : ModelDecay(scene, index);
            model.load += first ? 512 : 0;
            model.load += target - texture.resident > (model.low ? 1u : 2u) ? 256 : 0;
        }
    }

    CHECK(cancelled == planner.Cancellations().Size());
    usize deferred = 0;
    // 한 방향에서 우선순위가 가장 큰 것을 하나씩 고른다. 막힌 첫 전송의 크기를 돌려준다.
    const auto take = [&](Span<const MipTransferRequest> requests, bool rises,
                          int64 available) noexcept {
        int64 blocked = 0;
        usize taken = 0;
        for (;;) {
            usize best = TextureCount;
            for (usize index = 0; index < TextureCount; ++index) {
                const bool sameWay = waits[index] && (models[index].budgeted >
                                                      scene.textures[index].resident) == rises;
                if (sameWay && (best == TextureCount || models[index].load > models[best].load ||
                                (models[index].load == models[best].load &&
                                 ModelWinsTie(scene, index, best)))) {
                    best = index;
                }
            }

            if (best == TextureCount) {
                break;
            }

            waits[best] = false;
            const int64 bytes =
                static_cast<int64>(scene.textures[best].desc.BytesFor(models[best].budgeted));
            // 상한보다 큰 전송은 자리가 통째로 비었을 때만 나간다.
            const bool alone = available == static_cast<int64>(scene.settings.temporaryBytes);
            if (blocked != 0 || (bytes > available && !alone)) {
                blocked = blocked != 0 ? blocked : bytes;
                ++deferred;
                continue;
            }

            available -= bytes;
            CHECK(taken < requests.Size());
            if (taken >= requests.Size()) {
                return blocked;
            }

            const MipTransferRequest& request = requests[taken];
            CHECK(request.texture == handles.textures[best]);
            CHECK(request.residentMips == scene.textures[best].resident);
            CHECK(request.targetMips == models[best].budgeted);
            CHECK(request.priority == models[best].load);
            const Model& model = models[best];
            const uint32 resident = scene.textures[best].resident;
            const StreamingTextureDesc& desc = scene.textures[best].desc;
            const bool first = model.full || desc.terrain || desc.highPriority;
            const uint32 shown = math::Min(model.budgeted, model.visible);
            CHECK(request.urgent ==
                  (shown > resident && (first || shown > resident + (model.low ? 1u : 2u))));
            ++taken;
        }

        CHECK(taken == requests.Size());
        return blocked;
    };
    const int64 reserved = take(planner.StreamOuts(), false, outBytes);
    (void)take(planner.StreamIns(), true, inBytes - reserved);
    CHECK(planner.Stats().deferredTransfers == deferred);
}

// 무작위 장면들이 지난 갈래의 수다.
struct Coverage {
    uint64 dropped = 0;
    uint64 kept = 0;
    usize requests = 0;
    usize cancellations = 0;
    usize deferred = 0;
    usize urgent = 0;
    usize expiring = 0;
    usize unknown = 0;
    usize shown = 0;
    usize hidden = 0;
};

// 계획과 모형을 한 계산 나아간 뒤 모든 결과를 견준다.
void RunAndCheck(ResidencyPlanner& planner, Scene& scene, const Handles& handles,
                 Coverage& coverage) noexcept {
    RunScene(planner, scene, nullptr);
    usize expiring = 0;
    for (SceneUse& use : scene.uses) {
        StepHistory(scene, use);
        expiring += use.history.expiring ? 1u : 0u;
    }

    Model models[TextureCount];
    Model ideal[TextureCount];
    for (usize index = 0; index < TextureCount; ++index) {
        PlanModel(scene, index, models[index]);
        ideal[index] = models[index];
    }

    BudgetModels(scene, models);
    for (usize index = 0; index < TextureCount; ++index) {
        auto found = planner.FindResidency(handles.textures[index]);
        REQUIRE(found);
        const TextureResidency& result = found.Value();
        CHECK(result.minMips == models[index].minimum);
        CHECK(result.maxMips == models[index].maximum);
        CHECK(result.visibleMips == models[index].visible);
        CHECK(result.hiddenMips == models[index].hidden);
        CHECK(result.idealMips == ideal[index].budgeted);
        CHECK(result.looksLowResolution == models[index].low);
        CHECK(result.sizeUnknown == models[index].unknown);
        CHECK(result.retentionPriority == models[index].retention);
        CHECK(result.budgetedMips == models[index].budgeted);
        coverage.unknown += result.sizeUnknown ? 1u : 0u;
        coverage.shown += result.visibleMips > result.hiddenMips ? 1u : 0u;
        coverage.hidden += result.visibleMips < result.hiddenMips ? 1u : 0u;
    }

    CheckRequests(planner, scene, handles, models);
    CHECK(planner.Stats().expiringUses == expiring);
    CHECK(planner.Stats().useCount == UseCount);
    for (const MipTransferRequest& request : planner.StreamIns()) {
        coverage.urgent += request.urgent ? 1u : 0u;
    }

    coverage.dropped += planner.Stats().droppedMips;
    coverage.kept += planner.Stats().keptMips;
    coverage.requests += planner.StreamIns().Size() + planner.StreamOuts().Size();
    coverage.cancellations += planner.Cancellations().Size();
    coverage.deferred += planner.Stats().deferredTransfers;
    coverage.expiring += expiring;
}

} // namespace

TEST(TextureStreaming_RandomScenesMatchReference) {
    Coverage coverage;
    for (uint64 seed = 1; seed <= 200; ++seed) {
        Scene scene;
        MakeScene(scene, seed);
        SystemAllocator allocator;
        ResidencyPlanner planner(allocator);
        Handles handles;
        Register(planner, scene, handles);
        // 물체와 텍스처는 그대로이고 카메라만 움직인다.
        RandomStream random(seed + 500);
        for (uint32 cycle = 0; cycle < 5; ++cycle) {
            RunAndCheck(planner, scene, handles, coverage);
            MoveViews(scene, random);
        }
    }

    // 무작위 장면이 모든 갈래를 지났는지다.
    CHECK(coverage.dropped > 100 && coverage.kept > 100 && coverage.requests > 100);
    CHECK(coverage.cancellations > 100 && coverage.deferred > 100 && coverage.urgent > 100);
    CHECK(coverage.expiring > 100 && coverage.unknown > 100);
    CHECK(coverage.shown > 100 && coverage.hidden > 100);
}

TEST(TextureStreaming_SplitAndParallelCyclesMatchOneStep) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    WorkerSchedulerConfig config;
    config.workerCount = 3;
    REQUIRE(scheduler.Start(config));
    for (uint64 seed = 1; seed <= 20; ++seed) {
        Scene scene;
        MakeScene(scene, seed);
        scene.settings.framesPerUpdate = 1;
        for (const uint32 steps : {2u, 5u, 7u, 1000u}) {
            ResidencyPlanner whole(allocator);
            Handles handles;
            Register(whole, scene, handles);
            Scene split = scene;
            split.settings.framesPerUpdate = steps;
            ResidencyPlanner planner(allocator);
            Handles other;
            Register(planner, split, other);
            // 앞 계산에서 이어지는 값도 같은지 몇 번 이어서 본다.
            RandomStream random(seed + 700);
            for (uint32 cycle = 0; cycle < 3; ++cycle) {
                MoveViews(split, random);
                RunScene(whole, split, nullptr);
                RunScene(planner, split, steps == 5 ? &scheduler : nullptr);
                CHECK(SameResults(whole, planner, handles));
            }
        }
    }

    REQUIRE(scheduler.Shutdown(WorkerShutdownMode::Drain));
}

TEST(TextureStreaming_ChangesBetweenCyclesMatchReference) {
    // 계획은 바뀐 것만 옮기고 앞 계산의 값을 이어 쓴다. 기록과 텍스처를 바꾸고, 지우고, 새로 넣어도
    // 늘 기준 모형과 같은지다.
    Coverage coverage;
    for (uint64 seed = 1; seed <= 10; ++seed) {
        Scene scene;
        MakeScene(scene, seed);
        SystemAllocator allocator;
        ResidencyPlanner planner(allocator);
        Handles handles;
        Register(planner, scene, handles);
        RandomStream random(seed + 1000);
        for (uint32 cycle = 0; cycle < 20; ++cycle) {
            for (uint32 change = 0; change < 30; ++change) {
                const usize at = random.NextUInt32Below(static_cast<uint32>(UseCount));
                SceneUse& use = scene.uses[at];
                const bool unsized = use.texture < UnsizedTextures;
                switch (random.NextUInt32Below(4)) {
                case 0: {
                    // 종류가 달라지면 잰 크기만 잊는다.
                    const StreamingUseKind kind = use.desc.kind;
                    use.desc = RandomUse(random, unsized);
                    use.history.measured = use.history.measured && kind == use.desc.kind;
                    REQUIRE(planner.UpdateUse(handles.uses[at], use.desc));
                    break;
                }
                case 1: {
                    // 같은 자리를 다시 쓰는 새 기록이다.
                    REQUIRE(planner.RemoveUse(handles.uses[at]));
                    use.history = {};
                    auto added = planner.AddUse(handles.textures[use.texture], use.desc);
                    REQUIRE(added);
                    handles.uses[at] = added.Value();
                    break;
                }
                case 2: {
                    // 크기만 바꾼다.
                    use.desc.texelFactor = random.NextFloatInRange(0.0f, 400.0f);
                    REQUIRE(planner.UpdateUse(handles.uses[at], use.desc));
                    break;
                }
                default: {
                    const usize index = random.NextUInt32Below(static_cast<uint32>(TextureCount));
                    SceneTexture& texture = scene.textures[index];
                    texture.desc.highPriority = !texture.desc.highPriority;
                    texture.resident = texture.requested;
                    REQUIRE(planner.UpdateTexture(handles.textures[index], texture.desc));
                    REQUIRE(planner.SetResidency(handles.textures[index], texture.resident,
                                                 texture.requested));
                    break;
                }
                }
            }

            MoveViews(scene, random);
            RunAndCheck(planner, scene, handles, coverage);
        }
    }

    CHECK(coverage.expiring > 100 && coverage.unknown > 100);
}

TEST(TextureStreaming_ManyUsesOnWorkersMatchOneThread) {
    // 조각 하나도 한 batch(1024개)보다 많은 기록이라 worker가 실제로 나눠 계산한다.
    constexpr usize ManyUses = 20000;
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    WorkerSchedulerConfig config;
    config.workerCount = 4;
    REQUIRE(scheduler.Start(config));
    ResidencyPlanner alone(allocator);
    ResidencyPlanner shared(allocator);
    RandomStream random(77);
    Handles handles;
    for (StreamingTextureHandle& texture : handles.textures) {
        const StreamingTextureDesc desc = SquareTexture(12, 3);
        auto first = alone.AddTexture(desc, 3);
        auto second = shared.AddTexture(desc, 3);
        REQUIRE(first && second && first.Value() == second.Value());
        texture = first.Value();
    }

    for (usize index = 0; index < ManyUses; ++index) {
        const TextureUseDesc desc = UseAt(random.NextFloatInRange(100.0f, 90000.0f),
                                          random.NextFloatInRange(0.0f, 100.0f), 10.0);
        const StreamingTextureHandle texture =
            handles.textures[random.NextUInt32Below(static_cast<uint32>(TextureCount))];
        auto first = alone.AddUse(texture, desc);
        auto second = shared.AddUse(texture, desc);
        REQUIRE(first && second);
    }

    StreamingViewpoint views[] = {ViewAt(0.0, 1920.0f), ViewAt(50000.0, 1280.0f, 3.0f)};
    ResidencyInput input;
    input.viewpoints = Span<const StreamingViewpoint>(views, 2);
    const auto run = [&input](ResidencyPlanner& planner, uint32 steps,
                              WorkerScheduler* workers) noexcept {
        ResidencySettings settings;
        settings.framesPerUpdate = steps;
        REQUIRE(planner.SetSettings(settings));
        REQUIRE(planner.Begin(input));
        while (planner.IsRunning()) {
            REQUIRE(planner.Advance(workers));
        }
    };
    double looked = 0.0;
    for (const uint32 steps : {1u, 3u, 5u}) {
        // 카메라가 앞으로 가며 뒤의 물체를 하나씩 벗어난다.
        views[0].frustum = LooksToward(Front, looked);
        views[1].frustum = LooksToward(Back, -20000.0 + looked);
        looked += 10000.0;
        input.elapsedFrames = 20;
        run(alone, 1, nullptr);
        CHECK(alone.Stats().useCount == ManyUses && shared.IsRunning() == false);
        run(shared, steps, &scheduler);
        CHECK(shared.Stats().expiringUses == alone.Stats().expiringUses);
        CHECK(shared.Stats().useCount == ManyUses);
        CHECK(SameResults(alone, shared, handles));
    }

    REQUIRE(scheduler.Shutdown(WorkerShutdownMode::Drain));
}

} // namespace texture_streaming_reference_tests_file
