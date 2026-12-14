#include "UeParityCheck.h"

#include "UeParityBaselines.generated.h"
#include "UeParityDifferences.h"
#include "UeParityScene.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::ui::ue_parity {

namespace ue_parity_check_file {

constexpr LogCategory LogUeParityCheck{"UiFramework.UeParity"};

// 위치·크기 허용값(px)이다. 계산 순서가 같으면 같은 float이 나와야 하므로 누적 오차만
// 받는다(47.5절).
constexpr float LayoutTolerance = 0.01f;

constexpr usize ItemBytes = 64;
constexpr usize ValueBytes = 256;

constexpr StringView EventNames[] = {"PointerEnter",  "PointerLeave", "PointerMove", "PointerDown",
                                     "PointerUp",     "KeyDown",      "KeyUp",       "Navigation",
                                     "FocusReceived", "FocusLost",    "Preprocessor"};
constexpr StringView PhaseNames[] = {"Preview", "Bubble", "Direct"};
constexpr StringView ResultNames[] = {"Handled", "Unhandled", "None"};
constexpr StringView CauseNames[] = {"None", "Pointer", "Navigation", "Direct"};

bool NearlyEqual(float a, float b) noexcept {
    const float delta = a > b ? a - b : b - a;
    return delta <= LayoutTolerance;
}

// none·window는 장면 마디 id로 못 쓰는 예약 이름이다(47.6절).
StringView NodeName(const SceneDesc& scene, uint16 node) noexcept {
    if (node == NoIndex) {
        return "none";
    }

    return node == WindowIndex ? StringView("window") : scene.nodes[node].id;
}

bool HasScene(StringView id) noexcept {
    for (const SceneDesc& scene : Scenes) {
        if (scene.id == id) {
            return true;
        }
    }

    return false;
}

// 장면 하나의 비교 상태다. 차이 표 사용 여부는 묶음 전체가 함께 쓴다.
class SceneComparison {
public:
    SceneComparison(Allocator& allocator, const SceneDesc& scene, Span<bool> used) noexcept
        : allocator_(allocator), scene_(scene), used_(used) {
    }

    bool Passed() const noexcept {
        return passed_;
    }

    // 값이 다른 항목 하나를 차이 표와 맞춰 본다.
    void Report(StringView item, StringView ue, StringView rocks) noexcept {
        for (usize i = 0; i < KnownDifferences.Size(); ++i) {
            const ParityDifference& difference = KnownDifferences[i];
            if (difference.scene == scene_.id && difference.item == item && difference.ue == ue &&
                difference.rocks == rocks) {
                used_[i] = true;
                return;
            }
        }

        passed_ = false;
        Log::Error(LogUeParityCheck, "Scene {Scene} item {Item}: UE {Ue}, Rocks {Rocks}", scene_.id,
                   item, ue, rocks);
    }

    void Fail() noexcept {
        passed_ = false;
    }

    void CompareLayout(Span<const LayoutLine> rocks) noexcept {
        if (rocks.Size() != scene_.layout.Size()) {
            Log::Error(LogUeParityCheck,
                       "Scene {Scene}: {Rocks} Rocks layout lines for {Ue} UE lines", scene_.id,
                       rocks.Size(), scene_.layout.Size());
            passed_ = false;
            return;
        }

        for (usize i = 0; i < rocks.Size(); ++i) {
            const LayoutLine& expected = scene_.layout[i];
            const LayoutLine& actual = rocks[i];
            if (expected.node != actual.node) {
                Log::Error(LogUeParityCheck,
                           "Scene {Scene}: layout line {Line} is node {Ue} in UE, {Rocks} in Rocks",
                           scene_.id, i, NodeName(scene_, expected.node),
                           NodeName(scene_, actual.node));
                passed_ = false;
                continue;
            }

            if (NearlyEqual(expected.x, actual.x) && NearlyEqual(expected.y, actual.y) &&
                NearlyEqual(expected.w, actual.w) && NearlyEqual(expected.h, actual.h) &&
                NearlyEqual(expected.scale, actual.scale)) {
                continue;
            }

            StringBuilder<ItemBytes> item(allocator_);
            StringBuilder<ValueBytes> ue(allocator_);
            StringBuilder<ValueBytes> rock(allocator_);
            item.AppendFormat("layout.{}", NodeName(scene_, expected.node));
            ue.AppendFormat("{} {} {} {} {}", expected.x, expected.y, expected.w, expected.h,
                            expected.scale);
            rock.AppendFormat("{} {} {} {} {}", actual.x, actual.y, actual.w, actual.h,
                              actual.scale);
            Report(item.View(), ue.View(), rock.View());
        }
    }

    void CompareRecords(Span<const RecordLine> rocks) noexcept {
        for (usize step = 0; step < scene_.steps.Size(); ++step) {
            StringBuilder<ValueBytes> ue(allocator_);
            StringBuilder<ValueBytes> rock(allocator_);
            AppendRecords(ue, scene_.records, static_cast<uint16>(step));
            AppendRecords(rock, rocks, static_cast<uint16>(step));
            if (ue.View() == rock.View()) {
                continue;
            }

            StringBuilder<ItemBytes> item(allocator_);
            item.AppendFormat("records.{}", scene_.steps[step].id);
            Report(item.View(), ue.View(), rock.View());
        }
    }

    void CompareStates(Span<const UserLine> users) noexcept {
        if (users.Size() != scene_.states.Size() * scene_.users) {
            Log::Error(LogUeParityCheck, "Scene {Scene}: Rocks state lines do not cover every step",
                       scene_.id);
            passed_ = false;
            return;
        }

        for (usize step = 0; step < scene_.states.Size(); ++step) {
            const StateLine& state = scene_.states[step];
            for (usize user = 0; user < state.users.Size(); ++user) {
                const UserLine& expected = state.users[user];
                const UserLine& actual = users[step * scene_.users + user];
                if (expected.capture != actual.capture) {
                    StringBuilder<ItemBytes> item(allocator_);
                    item.AppendFormat("capture.{}.{}", scene_.steps[step].id, user);
                    Report(item.View(), NodeName(scene_, expected.capture),
                           NodeName(scene_, actual.capture));
                }

                if (expected.focus == actual.focus && expected.cause == actual.cause) {
                    continue;
                }

                StringBuilder<ItemBytes> item(allocator_);
                StringBuilder<ValueBytes> ue(allocator_);
                StringBuilder<ValueBytes> rock(allocator_);
                item.AppendFormat("focus.{}.{}", scene_.steps[step].id, user);
                ue.AppendFormat("{} {}", NodeName(scene_, expected.focus),
                                CauseNames[static_cast<usize>(expected.cause)]);
                rock.AppendFormat("{} {}", NodeName(scene_, actual.focus),
                                  CauseNames[static_cast<usize>(actual.cause)]);
                Report(item.View(), ue.View(), rock.View());
            }
        }
    }

private:
    void AppendRecords(StringBuilderBase& out, Span<const RecordLine> lines,
                       uint16 step) const noexcept {
        bool first = true;
        for (const RecordLine& line : lines) {
            if (line.step != step) {
                continue;
            }

            out.AppendFormat("{}{}:{}/{}/{}", first ? StringView("") : StringView(", "),
                             NodeName(scene_, line.node),
                             EventNames[static_cast<usize>(line.event)],
                             PhaseNames[static_cast<usize>(line.phase)],
                             ResultNames[static_cast<usize>(line.result)]);
            first = false;
        }

        if (first) {
            out.Append("none");
        }
    }

    Allocator& allocator_;
    const SceneDesc& scene_;
    Span<bool> used_;
    bool passed_ = true;
};

} // namespace ue_parity_check_file

bool CheckUeParitySuite(Allocator& allocator, ParitySuite suite) noexcept {
    Array<bool> used(allocator);
    if (!used.TryResize(KnownDifferences.Size())) {
        return false;
    }

    bool passed = true;
    // 장면이 없어진 차이 항목은 어느 묶음에도 안 걸려 조용히 남으므로 묶음마다 실패로 본다.
    for (const ParityDifference& difference : KnownDifferences) {
        if (!ue_parity_check_file::HasScene(difference.scene)) {
            Log::Error(ue_parity_check_file::LogUeParityCheck,
                       "Known difference {Scene} {Item} names an unknown scene; remove it",
                       difference.scene, difference.item);
            passed = false;
        }
    }

    for (const SceneDesc& scene : Scenes) {
        if (scene.suite != suite) {
            continue;
        }

        UeParityScene run(allocator, scene);
        if (auto executed = run.Execute(); !executed) {
            Log::Error(ue_parity_check_file::LogUeParityCheck, "Scene {Scene}: Rocks run failed",
                       scene.id);
            passed = false;
            continue;
        }

        ue_parity_check_file::SceneComparison comparison(allocator, scene, used.View());
        comparison.CompareLayout(run.Layout());
        comparison.CompareRecords(run.Records());
        comparison.CompareStates(run.Users());
        passed = passed && comparison.Passed();
    }

    for (usize i = 0; i < KnownDifferences.Size(); ++i) {
        const ParityDifference& difference = KnownDifferences[i];
        bool inSuite = false;
        for (const SceneDesc& scene : Scenes) {
            inSuite = inSuite || (scene.suite == suite && scene.id == difference.scene);
        }

        if (inSuite && !used[i]) {
            Log::Error(ue_parity_check_file::LogUeParityCheck,
                       "Known difference {Scene} {Item} is no longer observed; remove it",
                       difference.scene, difference.item);
            passed = false;
        }
    }

    return passed;
}

} // namespace rocks::ui::ue_parity
