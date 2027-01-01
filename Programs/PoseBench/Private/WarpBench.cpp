#include "BenchTiming.h"
#include "WarpBench.h"

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/NamePool.h>
#include <MotionWarping/MotionWarpEvaluation.h>
#include <stdio.h>

#include <Base/InitializerList.h>

namespace rocks::pose_bench {

namespace {

// 1초 동작을 60번에 나눠 지난다. 구간은 그 가운데 48번이다.
constexpr uint32 FramesPerPlay = 60;
constexpr float WindowStart = 0.1f;
constexpr float WindowEnd = 0.9f;
// 한 회차에 적어도 이만큼 계산한다. 시계의 눈금이 한 번의 값에 섞이지 않게 한다.
constexpr uint32 FramesPerRound = 24000;

enum class WarpKind : uint8 {
    Outside,
    MoveAndTurn,
    BonePoint,
    Scale,
};

// 앞으로 3m를 가며 조금 도는 root다. 식으로 구하므로 읽는 비용이 거의 없다. 읽은 횟수를 센다.
class CountedAnimation final : public MotionWarpAnimation {
public:
    Transform3f ExtractMotion(float begin, float end) const noexcept override {
        ++reads;
        const Transform3f from = At(begin);
        const Transform3f to = At(end);
        return Transform3f(from.rotation.Conjugate() * to.rotation,
                           from.rotation.UnrotateVector(to.translation - from.translation),
                           Vec3::One());
    }

    Transform3f RootTransform(float time) const noexcept override {
        ++reads;
        return At(time);
    }

    Optional<Transform3f> BoneTransform(Name, float time) const noexcept override {
        ++boneReads;
        Transform3f bone = At(time);
        bone.translation = bone.translation + Vec3(40.0f, 0.0f, 120.0f);
        return bone;
    }

    float MotionEnd() const noexcept override {
        return 1.0f;
    }

    mutable uint64 reads = 0;
    mutable uint64 boneReads = 0;

private:
    static Transform3f At(float time) noexcept {
        // 작은 각이라 정규화한 근사로 충분하다.
        const float half = 0.2f * time;
        const float scale = 1.0f / math::Sqrt(1.0f + half * half);
        return Transform3f(Quat(0.0f, 0.0f, half * scale, scale),
                           Vec3(300.0f * time, 10.0f * time * time, 0.0f), Vec3::One());
    }
};

class SilentObserver final : public MotionWarpObserver {
public:
    void OnWindowBegan(uint32) noexcept override {
        ++windows;
    }

    void OnWindowEnded(uint32, MotionWarpWindowEnd) noexcept override {
    }

    void OnPointBoneMissing(uint32) noexcept override {
    }

    uint64 windows = 0;
};

// 캐릭터 하나가 갖는 것이다. 메시는 Actor의 자리에 붙어 있다.
struct WarpCharacter {
    MotionWarpStep step;
    Transform place = Transform(Quatd::Identity(), Vec3d::Zero(), Vec3d::One());
};

class WarpCase {
public:
    WarpCase(BenchAllocator& allocator, WarpKind kind, Name hand) noexcept
        : allocator_(allocator), warp_(allocator), scale_(), characters_(allocator), kind_(kind) {
        warp_.warpRotation = true;
        if (kind == WarpKind::BonePoint) {
            warp_.pointSource = MotionWarpPointSource::Bone;
            warp_.pointBone = hand;
        }
    }

    bool Run(const char* name, uint32 count, uint32 rounds) noexcept {
        while (characters_.Size() < count) {
            if (!characters_.TryPushBack(MakeCharacter())) {
                return false;
            }
        }

        const uint32 plays = math::Max(1u, FramesPerRound / (count * FramesPerPlay));
        const uint64 frames = uint64{count} * plays * FramesPerPlay;
        // 첫 회차는 캐시를 데운다.
        PlayAll(count, plays, true);
        const uint64 before = allocator_.AllocationCount();
        const BenchTiming plain = Measure(allocator_, rounds, frames,
                                          [&](uint32) noexcept { PlayAll(count, plays, false); });
        const uint64 measured = allocator_.AllocationCount();
        animation_.reads = 0;
        animation_.boneReads = 0;
        const BenchTiming all = Measure(allocator_, rounds, frames,
                                        [&](uint32) noexcept { PlayAll(count, plays, true); });
        // 두 측정이 모으는 시간의 수가 같으므로 할당도 같아야 한다.
        const bool isQuiet = allocator_.AllocationCount() - measured == measured - before;
        const double total = static_cast<double>(frames) * static_cast<double>(rounds);
        printf("  %-22s %5u characters: %8.3f us (median %8.3f), %5.2f root and %4.2f bone "
               "reads%s\n",
               name, count, all.minimum - plain.minimum, all.median - plain.median,
               static_cast<double>(animation_.reads) / total,
               static_cast<double>(animation_.boneReads) / total, isQuiet ? "" : "  ALLOCATES");
        return isQuiet && (observer_.windows > 0) == (kind_ != WarpKind::Outside);
    }

private:
    WarpCharacter MakeCharacter() const noexcept {
        WarpCharacter made;
        made.step.window.start = kind_ == WarpKind::Outside ? 1.0f - WindowStart : WindowStart;
        made.step.window.end = kind_ == WarpKind::Outside ? 1.0f : WindowEnd;
        if (kind_ == WarpKind::Scale) {
            made.step.window.scale = &scale_;
        } else {
            made.step.window.warp = &warp_;
        }

        made.step.target.exists = true;
        made.step.target.location = Vec3d(420.0, 60.0, 0.0);
        made.step.target.rotation =
            Quatd::FromUnitAxisAngle(Vec3d::UnitZ(), math::DegreesToRadians(35.0));
        return made;
    }

    // 캐릭터를 하나씩 끝까지 재생하지 않고, 게임처럼 프레임마다 모두 나아가게 한다.
    void PlayAll(uint32 count, uint32 plays, bool warps) noexcept {
        for (uint32 play = 0; play < plays; ++play) {
            for (uint32 index = 0; index < count; ++index) {
                characters_[index].place =
                    Transform(Quatd::Identity(), Vec3d::Zero(), Vec3d::One());
            }

            const uint32 last = kind_ == WarpKind::Outside ? FramesPerPlay * 9 / 10 : FramesPerPlay;
            for (uint32 frame = 0; frame < FramesPerPlay; ++frame) {
                // 구간 밖을 잴 때는 구간 앞까지만 되풀이한다.
                AnimationCompositionRange range;
                range.begin = static_cast<float>(frame % last) / FramesPerPlay;
                range.end = static_cast<float>(frame % last + 1) / FramesPerPlay;
                for (uint32 index = 0; index < count; ++index) {
                    Advance(characters_[index], range, warps);
                }
            }
        }
    }

    void Advance(WarpCharacter& character, const AnimationCompositionRange& range,
                 bool warps) noexcept {
        const MotionWarpInput input{animation_,
                                    Span<const AnimationCompositionRange>(&range, 1),
                                    character.place,
                                    character.place,
                                    Vec3d::UnitZ(),
                                    true,
                                    1.0};
        const Transform3f motion =
            WarpRootMotion(input, Span<MotionWarpStep>(&character.step, warps ? 1 : 0), observer_);
        const Transform3d place = character.place.ToTransform3d();
        character.place =
            Transform((place.rotation * Quatd(motion.rotation)).TryNormalize().Value(),
                      place.translation + place.rotation.RotateVector(Vec3d(motion.translation)),
                      Vec3d::One());
    }

    BenchAllocator& allocator_;
    MotionWarpEventSettings warp_;
    RootMotionScaleEventSettings scale_;
    CountedAnimation animation_;
    SilentObserver observer_;
    Array<WarpCharacter> characters_;
    WarpKind kind_;
};

} // namespace

bool MeasureWarp(BenchAllocator& allocator, uint32 characters, uint32 rounds) noexcept {
    NamePool names(allocator);
    if (!names.Initialize(NamePoolConfig{})) {
        return false;
    }

    const auto hand = names.TryIntern("hand_r");
    if (!hand) {
        return false;
    }

    struct Row {
        const char* name;
        WarpKind kind;
    };

    constexpr Row Rows[] = {{"outside the window", WarpKind::Outside},
                            {"move and turn", WarpKind::MoveAndTurn},
                            {"bone warp point", WarpKind::BonePoint},
                            {"scale", WarpKind::Scale}};
    printf("Motion warping, one window, per character and frame:\n");
    for (const Row& row : Rows) {
        WarpCase measured(allocator, row.kind, hand.Value());
        for (const uint32 count : {1u, characters}) {
            if (!measured.Run(row.name, count, rounds)) {
                printf("  %s: failed\n", row.name);
                return false;
            }
        }
    }

    return true;
}

} // namespace rocks::pose_bench
