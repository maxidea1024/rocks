#pragma once

#include "AnimationGraphPlayTestScene.h"

#include <Animation/Composition/BlendEasing.h>
#include <AnimationGraph/Nodes/AnimationPlayRandomProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationPlayRandomProperties.h>
#include <AnimationGraph/Nodes/AnimationRandomEntry.generated.h>
#include <AnimationGraph/Nodes/AnimationRandomEntry.h>

// 무작위 재생의 시험이 함께 쓰는 장면이다(Docs/Design/AnimationGraph 17.7절).
namespace animation_graph_play_test {

// 원소 하나다. 순서를 세기 쉽게 섞지 않고 바로 바뀐다.
struct RandomEntry {
    uint32 clip = 0;
    float chance = 1.0f;
    uint32 minLoops = 0;
    uint32 maxLoops = 0;
    float minRate = 1.0f;
    float maxRate = 1.0f;
    float blendSeconds = 0.0f;
    BlendEasing easing = BlendEasing::Linear;
};

struct RandomPlayOptions {
    bool shuffle = false;
    bool ignoreForAutomatic = false;
};

// scene에 무작위 재생 노드를 더하고 그 번호를 돌려준다.
inline uint32 PlayRandom(PlayScene& scene, Span<const RandomEntry> entries,
                         const RandomPlayOptions& options = {}) noexcept {
    Array<Array<uint8>> records(scene.Memory());
    for (const RandomEntry& entry : entries) {
        CHECK(records.TryPushBack(
            scene.Record<AnimationRandomEntry>([&](NodePropertyWriter& writer) noexcept {
                return writer.WriteGuid("clip", ClipGuid(entry.clip)) &&
                       writer.WriteFloat("chance", entry.chance) &&
                       writer.WriteInteger("minLoops", entry.minLoops) &&
                       writer.WriteInteger("maxLoops", entry.maxLoops) &&
                       writer.WriteFloat("minRate", entry.minRate) &&
                       writer.WriteFloat("maxRate", entry.maxRate) &&
                       writer.WriteFloat("blendDuration", entry.blendSeconds) &&
                       writer.WriteEnum("easing", entry.easing);
            })));
    }

    const uint32 node = scene.t.Pose(AnimationPlayRandomNodeKey, {});
    scene.Properties<AnimationPlayRandomProperties>([&](NodePropertyWriter& writer) noexcept {
        return writer.WriteRecordArray("entries", GeneratedType<AnimationRandomEntry>::Schema(),
                                       records.View()) &&
               writer.WriteBool("shuffle", options.shuffle) &&
               writer.WriteBool("ignoreForAutomatic", options.ignoreForAutomatic);
    });
    return node;
}

// 출력 <- 무작위 재생이다. 원소가 둘이고 shuffle이면 둘이 번갈아 나온다.
struct RandomPlayScene : PlayScene {
    bool Build(Span<const RandomEntry> entries, const RandomPlayOptions& options = {},
               uint64 seed = 1) noexcept {
        (void)t.Pose(AnimationOutputNodeKey, {1});
        (void)PlayRandom(*this, entries, options);
        return Start() && Restart(seed);
    }

    // 둘이 번갈아 나오게 만든다.
    bool BuildPair(const RandomEntry& first, const RandomEntry& second) noexcept {
        const RandomEntry entries[] = {first, second};
        RandomPlayOptions options;
        options.shuffle = true;
        return Build(entries, options);
    }

    // seed로 새 인스턴스를 만든다.
    bool Restart(uint64 seed) noexcept {
        auto instance = SharedPtr<AnimationGraphInstance>::TryMake(Memory(), Memory());
        if (!instance || !instance.Value()->Initialize(binding, seed)) {
            return false;
        }

        graph = Move(instance.Value());
        return true;
    }

    // x가 0, Spacing, Spacing * 2, …에 머무는 1초 클립을 더한다.
    bool AddHolds(uint32 count) noexcept {
        for (uint32 index = 0; index < count; ++index) {
            if (!AddHold(static_cast<float>(index) * Spacing)) {
                return false;
            }
        }

        return true;
    }

    // 섞지 않는 1초 클립 하나를 끝까지 재생하고 그 클립의 번호를 돌려준다.
    uint32 PlayOne() noexcept {
        (void)Slide(0.5);
        return static_cast<uint32>(Slide(0.5) / Spacing + 0.5f);
    }

    static constexpr float Spacing = 8.0f;
};

} // namespace animation_graph_play_test
