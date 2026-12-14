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
// 실패 로그의 값 조각 크기다(Log 기록 하나의 한도 LogLazyMessageBytes보다 넉넉히 작게).
constexpr usize ValuePieceBytes = 200;

constexpr StringView EventNames[] = {"PointerEnter",  "PointerLeave", "PointerMove", "PointerDown",
                                     "PointerUp",     "KeyDown",      "KeyUp",       "Navigation",
                                     "FocusReceived", "FocusLost"};
constexpr StringView PhaseNames[] = {"Preview", "Bubble", "Direct"};
constexpr StringView ResultNames[] = {"Handled", "Unhandled", "None",   "Escape",        "Stop",
                                      "Wrap",    "Explicit",  "Custom", "CustomBoundary"};
constexpr StringView CauseNames[] = {"None", "Pointer", "Navigation", "Direct"};

bool NearlyEqual(float a, float b) noexcept {
    const float delta = a > b ? a - b : b - a;
    return delta <= LayoutTolerance;
}

// none·window·preprocessor는 장면 마디 id로 못 쓰는 예약 이름이다(47.6절).
StringView NodeName(const SceneDesc& scene, uint16 node) noexcept {
    if (node == NoIndex) {
        return "none";
    }

    if (node == PreprocessorIndex) {
        return StringView("preprocessor");
    }

    return node == WindowIndex ? StringView("window") : scene.nodes[node].id;
}

const LayoutLine* FindLine(Span<const LayoutLine> lines, uint16 node) noexcept {
    for (const LayoutLine& line : lines) {
        if (line.node == node) {
            return &line;
        }
    }

    return nullptr;
}

void AppendLine(StringBuilder<ValueBytes>& text, const LayoutLine* line) noexcept {
    if (line == nullptr) {
        text.Append("absent");
        return;
    }

    text.AppendFormat("{} {} {} {} {}", line->x, line->y, line->w, line->h, line->scale);
}

constexpr StringView Wildcard = "*";

// 차이 표 장면 패턴이다: "*"은 모든 장면, 그 밖에는 같은 이름이다(UeParityDifferences.h).
bool SceneMatches(StringView pattern, StringView scene) noexcept {
    return pattern == Wildcard || pattern == scene;
}

// 차이 표 항목 패턴이다: "*"은 모두, "*"로 끝나면 앞부분으로 시작하는
// 값이다(UeParityDifferences.h).
bool ItemMatches(StringView pattern, StringView value) noexcept {
    if (pattern == Wildcard) {
        return true;
    }

    if (pattern.EndsWith(Wildcard, StringComparison::CaseSensitive)) {
        return value.StartsWith(pattern.SliceBytes(0, pattern.ByteCount() - Wildcard.ByteCount()),
                                StringComparison::CaseSensitive);
    }

    return pattern == value;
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
            if (SceneMatches(difference.scene, scene_.id) && ItemMatches(difference.item, item) &&
                difference.ue == ue && difference.rocks == rocks) {
                used_[i] = true;
                return;
            }
        }

        passed_ = false;
        Log::Error(LogUeParityCheck, "Scene {Scene} item {Item} differs", scene_.id, item);
        LogValue("UE", ue);
        LogValue("Rocks", rocks);
    }

    // 값을 조각으로 나눠 적는다. Log 기록 하나는 LogLazyMessageBytes에서 잘리는데, 기록 줄 값은
    // 그보다 길 수 있다(차이 표에 값 그대로를 옮겨야 한다 — 47.6절). 조각을 이어 붙이면 원래
    // 값이다.
    void LogValue(StringView label, StringView value) noexcept {
        usize offset = 0;
        usize part = 0;
        do {
            const usize size = value.ByteCount() - offset < ValuePieceBytes
                                   ? value.ByteCount() - offset
                                   : ValuePieceBytes;
            Log::Error(LogUeParityCheck, "  {Label} {Part}: [{Value}]", label, part,
                       value.SliceBytes(offset, size));
            offset += size;
            ++part;
        } while (offset < value.ByteCount());
    }

    void Fail() noexcept {
        passed_ = false;
    }

    // 마디마다 줄을 비교한다. 접혀 줄이 없는 마디는 absent다(47.3절).
    void CompareLayout(Span<const LayoutLine> rocks) noexcept {
        for (usize node = 0; node < scene_.nodes.Size(); ++node) {
            const LayoutLine* expected = FindLine(scene_.layout, static_cast<uint16>(node));
            const LayoutLine* actual = FindLine(rocks, static_cast<uint16>(node));
            if (expected == nullptr && actual == nullptr) {
                continue;
            }

            if (expected != nullptr && actual != nullptr && NearlyEqual(expected->x, actual->x) &&
                NearlyEqual(expected->y, actual->y) && NearlyEqual(expected->w, actual->w) &&
                NearlyEqual(expected->h, actual->h) &&
                NearlyEqual(expected->scale, actual->scale)) {
                continue;
            }

            StringBuilder<ItemBytes> item(allocator_);
            StringBuilder<ValueBytes> ue(allocator_);
            StringBuilder<ValueBytes> rock(allocator_);
            item.AppendFormat("layout.{}", scene_.nodes[node].id);
            AppendLine(ue, expected);
            AppendLine(rock, actual);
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

    void CompareStates(Span<const UserLine> users, Span<const uint16> menus) noexcept {
        if (users.Size() != scene_.states.Size() * scene_.users ||
            menus.Size() != scene_.states.Size()) {
            Log::Error(LogUeParityCheck, "Scene {Scene}: Rocks state lines do not cover every step",
                       scene_.id);
            passed_ = false;
            return;
        }

        for (usize step = 0; step < scene_.states.Size(); ++step) {
            const StateLine& state = scene_.states[step];
            if (state.menu != menus[step]) {
                StringBuilder<ItemBytes> item(allocator_);
                item.AppendFormat("menu.{}", scene_.steps[step].id);
                Report(item.View(), NodeName(scene_, state.menu), NodeName(scene_, menus[step]));
            }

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
        if (difference.scene != ue_parity_check_file::Wildcard &&
            !ue_parity_check_file::HasScene(difference.scene)) {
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
        comparison.CompareStates(run.Users(), run.Menus());
        passed = passed && comparison.Passed();
    }

    for (usize i = 0; i < KnownDifferences.Size(); ++i) {
        const ParityDifference& difference = KnownDifferences[i];
        // 모든 장면 항목("*")은 쓰임 검사에서 빠진다. 같은 원인의 고정 장면 항목 하나가 대신
        // 검사된다.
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
