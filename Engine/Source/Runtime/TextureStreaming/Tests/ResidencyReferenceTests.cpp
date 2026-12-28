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
constexpr uint64 Now = 20000;

struct SceneTexture {
    StreamingTextureDesc desc;
    uint32 resident = 0;
    uint32 requested = 0;
    uint64 drawn = NeverDrawnFrame;
};

struct SceneUse {
    TextureUseDesc desc;
    usize texture = 0;
    uint64 drawn = NeverDrawnFrame;
};

struct Scene {
    SceneTexture textures[TextureCount];
    SceneUse uses[UseCount];
    StreamingViewpoint views[ViewCount];
    ResidencySettings settings;
    uint64 nonStreamingBytes = 0;
    bool drawnFramesKnown = false;
};

uint64 RandomFrame(RandomStream& random) noexcept {
    switch (random.NextUInt32Below(4)) {
    case 0:
        return NeverDrawnFrame;
    case 1:
        return Now - random.NextUInt32Below(60);
    default:
        return Now - random.NextUInt32Below(12000);
    }
}

void MakeScene(Scene& scene, uint64 seed) noexcept {
    RandomStream random(seed);
    for (SceneTexture& texture : scene.textures) {
        const uint32 mips = 6 + random.NextUInt32Below(8);
        const uint32 tail = 1 + random.NextUInt32Below(5);
        StreamingTextureDesc desc = SquareTexture(mips, tail, 1 + random.NextUInt32Below(4));
        desc.assetScale = random.NextBool() ? 0.71f : 1.0f;
        desc.streamedMips = random.NextUInt32Below(4) == 0 ? 3 : -1;
        desc.mipBias = random.NextUInt32Below(5) == 0 ? 1 : 0;
        desc.cinematicMips = random.NextUInt32Below(6) == 0 ? 1 : 0;
        desc.useCinematicMips = random.NextBool();
        desc.optionalMips = random.NextUInt32Below(4) == 0 ? 1 : 0;
        desc.optionalMipsAvailable = random.NextBool();
        desc.forceResident = random.NextUInt32Below(12) == 0;
        desc.terrain = random.NextUInt32Below(12) == 0;
        desc.hierarchicalLod = random.NextUInt32Below(12) == 0;
        desc.highPriority = random.NextUInt32Below(5) == 0;
        desc.lightmap = random.NextUInt32Below(8) == 0;
        desc.tieBreaker = random.NextUInt32Below(3);
        texture.desc = desc;
        texture.resident = tail + random.NextUInt32Below(mips - tail + 1);
        texture.requested = random.NextUInt32Below(3) == 0
                                ? tail + random.NextUInt32Below(mips - tail + 1)
                                : texture.resident;
        texture.drawn = RandomFrame(random);
    }

    for (SceneUse& use : scene.uses) {
        const float x = random.NextFloatInRange(-5000.0f, 5000.0f);
        use.desc =
            UseAt(x, random.NextFloatInRange(0.0f, 400.0f), random.NextFloatInRange(1.0f, 300.0f));
        const uint32 kind = random.NextUInt32Below(20);
        if (kind == 0) {
            use.desc = FixedUse(random.NextFloatInRange(0.0f, 2048.0f));
        } else if (kind == 1) {
            use.desc.kind = StreamingUseKind::FullMips;
        }

        use.desc.loadFully = random.NextUInt32Below(20) == 0;
        // 뒤의 텍스처 일부는 기록이 없다.
        use.texture = random.NextUInt32Below(static_cast<uint32>(TextureCount - 8));
        use.drawn = RandomFrame(random);
    }

    for (StreamingViewpoint& view : scene.views) {
        view =
            ViewAt(random.NextFloatInRange(-5000.0f, 5000.0f),
                   random.NextFloatInRange(640.0f, 3840.0f), random.NextFloatInRange(0.5f, 4.0f));
    }

    scene.settings = ResidencySettings{};
    scene.settings.poolBytes = (20ull + random.NextUInt32Below(300)) * Mebibyte;
    scene.settings.marginBytes = random.NextUInt32Below(5) * Mebibyte;
    scene.settings.temporaryBytes = (4ull + random.NextUInt32Below(60)) * Mebibyte;
    scene.settings.maxEffectiveScreenSize = random.NextBool() ? 2048.0f : 0.0f;
    // 0.5보다 작으면 숨은 텍스처가 양보한 mip이 둘 이상이 된다.
    constexpr float HiddenScales[] = {0.1f, 0.25f, 0.5f, 1.0f};
    scene.settings.hiddenScale = HiddenScales[random.NextUInt32Below(4)];
    scene.nonStreamingBytes = random.NextUInt32Below(20) * Mebibyte;
    scene.drawnFramesKnown = random.NextUInt32Below(4) != 0;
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

bool DrawnWithin(uint64 frame, uint64 window) noexcept {
    return frame != NeverDrawnFrame && frame + window >= Now;
}

int32 ModelDecay(uint64 drawn, bool known) noexcept {
    if (!known) {
        return 255;
    }

    return drawn == NeverDrawnFrame
               ? 1
               : math::Clamp(255 - static_cast<int32>((Now - drawn) / 60), 1, 255);
}

uint64 LastDrawn(const Scene& scene, usize index) noexcept {
    uint64 drawn = scene.textures[index].drawn;
    for (const SceneUse& use : scene.uses) {
        if (use.texture == index) {
            drawn = math::Max(drawn, use.drawn);
        }
    }

    return drawn;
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

    model.maximum = math::Clamp(
        desc.mipCount - math::Min(bias, desc.mipCount - tail), tail,
        desc.optionalMipsAvailable && texture.resident >= required ? desc.mipCount : required);
    model.minimum = desc.streamedMips > 0
                        ? math::Clamp(desc.mipCount - static_cast<uint32>(desc.streamedMips), tail,
                                      model.maximum)
                        : tail;

    double all = 0.0;
    double visible = 0.0;
    bool used = false;
    for (const SceneUse& use : scene.uses) {
        if (use.texture != index) {
            continue;
        }

        used = true;
        const bool seen = !scene.drawnFramesKnown || DrawnWithin(use.drawn, 30);
        if (use.desc.kind == StreamingUseKind::FixedSize) {
            all = math::Max<double>(all, use.desc.texelFactor);
            visible = math::Max<double>(visible, use.desc.texelFactor);
        } else if (use.desc.kind == StreamingUseKind::FullMips) {
            all = Everything;
            visible = seen ? Everything : visible;
        } else {
            for (const StreamingViewpoint& view : scene.views) {
                double width = view.sampleWidth;
                if (scene.settings.maxEffectiveScreenSize > 0.0f) {
                    width = math::Min<double>(width, scene.settings.maxEffectiveScreenSize);
                }

                const double base =
                    use.desc.texelFactor * width * 0.5 / ModelDistance(view, use.desc.bounds);
                all = math::Max(all, base * math::Min(view.boost, 1.5f));
                visible = seen ? math::Max(visible, base * view.boost) : visible;
            }

            all = use.desc.loadFully ? Everything : all;
        }
    }

    const double top = static_cast<double>(1u << (model.maximum - 1));
    if (all < Everything && visible < Everything) {
        model.low = math::Max(all, visible) > 0.0 &&
                    math::Max(math::Max(all, visible), top) / top >= desc.assetScale * 2.0;
        all *= desc.assetScale;
        visible *= desc.assetScale;
    }

    if (!used) {
        if (!scene.drawnFramesKnown || DrawnWithin(texture.drawn, 5400)) {
            all = top;
        }

        if (!scene.drawnFramesKnown || DrawnWithin(texture.drawn, 300)) {
            visible = top;
        }
    }

    all = desc.forceResident ? Everything : all;
    model.full = all >= Everything || visible >= Everything;
    model.visible = ModelMips(visible, model);
    const bool scaled = !desc.terrain && !model.full && !model.low;
    model.hidden = ModelMips(scaled ? all * scene.settings.hiddenScale : all, model);
    model.budgeted = math::Max(model.visible, model.hidden);
    model.missing = scaled ? math::Max(ModelMips(all, model), model.budgeted) - model.budgeted : 0;

    const uint64 bytes = desc.BytesFor(model.budgeted);
    const bool huge = bytes >= 8 * Mebibyte && !desc.lightmap;
    const bool seen = model.visible >= model.hidden && visible > 0.0;
    const bool wanted = all > 0.0 || visible > 0.0;
    model.retention = 0;
    model.retention += desc.terrain || model.full || (model.low && !huge) ? 2048 : 0;
    model.retention += seen ? 1024 : 0;
    model.retention += wanted && !huge ? 512 : 0;
    model.retention += desc.highPriority || (wanted && bytes <= 200 * 1024) ? 256 : 0;
    model.retention += seen ? 0 : ModelDecay(LastDrawn(scene, index), scene.drawnFramesKnown);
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
    const uint64 taken = scene.nonStreamingBytes + scene.settings.marginBytes;
    const int64 budget = static_cast<int64>(scene.settings.poolBytes) - static_cast<int64>(taken);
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
            if (desc.terrain || desc.hierarchicalLod || model.budgeted <= model.minimum) {
                continue;
            }

            changed = true;
            if (model.missing > 0) {
                --model.missing;
            } else {
                total -= bytesOf(index, model.budgeted) - bytesOf(index, model.budgeted - 1);
                --model.budgeted;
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
        REQUIRE(planner.ReportTextureDrawn(added.Value(), texture.drawn));
    }

    for (usize index = 0; index < UseCount; ++index) {
        const SceneUse& use = scene.uses[index];
        auto added = planner.AddUse(handles.textures[use.texture], use.desc);
        REQUIRE(added);
        handles.uses[index] = added.Value();
        REQUIRE(planner.ReportUseDrawn(added.Value(), use.drawn));
    }
}

void RunScene(ResidencyPlanner& planner, const Scene& scene, WorkerScheduler* scheduler) noexcept {
    ResidencyInput input;
    input.viewpoints = Span<const StreamingViewpoint>(scene.views, ViewCount);
    input.confirmedFrame = Now;
    input.drawnFramesKnown = scene.drawnFramesKnown;
    input.nonStreamingBytes = scene.nonStreamingBytes;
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
            model.load = seen ? 1024 : ModelDecay(LastDrawn(scene, index), scene.drawnFramesKnown);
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
            CHECK(request.urgent == (rises && models[best].budgeted <= models[best].visible &&
                                     models[best].load >= 1024 + 256));
            ++taken;
        }

        CHECK(taken == requests.Size());
        return blocked;
    };
    const int64 reserved = take(planner.StreamOuts(), false, outBytes);
    (void)take(planner.StreamIns(), true, inBytes - reserved);
    CHECK(planner.Stats().deferredTransfers == deferred);
}

} // namespace

TEST(TextureStreaming_RandomScenesMatchReference) {
    uint64 dropped = 0;
    uint64 kept = 0;
    usize requests = 0;
    usize cancellations = 0;
    usize deferred = 0;
    for (uint64 seed = 1; seed <= 200; ++seed) {
        Scene scene;
        MakeScene(scene, seed);
        SystemAllocator allocator;
        ResidencyPlanner planner(allocator);
        Handles handles;
        Register(planner, scene, handles);
        RunScene(planner, scene, nullptr);

        Model models[TextureCount];
        for (usize index = 0; index < TextureCount; ++index) {
            PlanModel(scene, index, models[index]);
        }

        Model ideal[TextureCount];
        for (usize index = 0; index < TextureCount; ++index) {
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
            CHECK(result.retentionPriority == models[index].retention);
            CHECK(result.budgetedMips == models[index].budgeted);
        }

        CheckRequests(planner, scene, handles, models);
        dropped += planner.Stats().droppedMips;
        kept += planner.Stats().keptMips;
        requests += planner.StreamIns().Size() + planner.StreamOuts().Size();
        cancellations += planner.Cancellations().Size();
        deferred += planner.Stats().deferredTransfers;
    }

    // 무작위 장면이 모든 갈래를 지났는지다.
    CHECK(dropped > 100 && kept > 100 && requests > 100 && cancellations > 100 && deferred > 100);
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
        ResidencyPlanner whole(allocator);
        Handles handles;
        Register(whole, scene, handles);
        RunScene(whole, scene, nullptr);
        for (const uint32 steps : {2u, 5u, 7u, 1000u}) {
            Scene split = scene;
            split.settings.framesPerUpdate = steps;
            ResidencyPlanner planner(allocator);
            Handles other;
            Register(planner, split, other);
            RunScene(planner, split, steps == 5 ? &scheduler : nullptr);
            CHECK(SameResults(whole, planner, handles));
        }
    }

    REQUIRE(scheduler.Shutdown(WorkerShutdownMode::Drain));
}

TEST(TextureStreaming_ChangedPlannerMatchesNewPlanner) {
    // 바뀐 것만 옮기는 계획이, 같은 상태로 새로 만든 계획과 늘 같은 결과를 내는지다.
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
                switch (random.NextUInt32Below(3)) {
                case 0:
                    use.desc = UseAt(random.NextFloatInRange(-5000.0f, 5000.0f),
                                     random.NextFloatInRange(0.0f, 400.0f), 20.0);
                    REQUIRE(planner.UpdateUse(handles.uses[at], use.desc));
                    break;
                case 1:
                    use.drawn = Now - random.NextUInt32Below(20);
                    REQUIRE(planner.RemoveUse(handles.uses[at]));
                    {
                        auto added = planner.AddUse(handles.textures[use.texture], use.desc);
                        REQUIRE(added);
                        handles.uses[at] = added.Value();
                    }

                    REQUIRE(planner.ReportUseDrawn(handles.uses[at], use.drawn));
                    break;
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

            ResidencyPlanner fresh(allocator);
            Handles other;
            Register(fresh, scene, other);
            RunScene(planner, scene, nullptr);
            RunScene(fresh, scene, nullptr);
            CHECK(SameResults(planner, fresh, handles));
        }
    }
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
        const uint64 drawn = RandomFrame(random);
        REQUIRE(alone.ReportUseDrawn(first.Value(), drawn) &&
                shared.ReportUseDrawn(second.Value(), drawn));
    }

    const StreamingViewpoint views[] = {ViewAt(0.0, 1920.0f), ViewAt(50000.0, 1280.0f, 3.0f)};
    ResidencyInput input;
    input.viewpoints = views;
    input.confirmedFrame = Now;
    input.drawnFramesKnown = true;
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
    run(alone, 1, nullptr);
    CHECK(alone.Stats().useCount == ManyUses);
    for (const uint32 steps : {1u, 3u, 5u}) {
        run(shared, steps, &scheduler);
        CHECK(shared.Stats().useCount == ManyUses);
        CHECK(SameResults(alone, shared, handles));
    }

    REQUIRE(scheduler.Shutdown(WorkerShutdownMode::Drain));
}

} // namespace texture_streaming_reference_tests_file
