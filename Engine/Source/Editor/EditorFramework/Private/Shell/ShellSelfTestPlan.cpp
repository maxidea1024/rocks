#include "ShellSelfTestPlan.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NumberText.h>

namespace rocks::editor {

namespace {

// 도는 차례는 RunShellSelfTest가 정하고 이 표는 그것을 따라 적는다. seconds는 2026-12-31의
// 실행(WARP, 스레드 20개)에서 쟀다.
constexpr ShellSelfTestCheck Checks[] = {
    {.name = "Shell.Pixels"},
    {.name = "Shell.SceneRendering", .seconds = 2},
    {.name = "Shell.Layout"},
    {.name = "Shell.OutputLog"},
    {.name = "Shell.PanelPlaces"},
    {.name = "Shell.MessageLog"},
    {.name = "Shell.Drawers", .seconds = 3},
    {.name = "Shell.Sidebar", .seconds = 2},
    {.name = "Shell.SidePanel", .seconds = 2},
    {.name = "Shell.HomeTab"},
    {.name = "Shell.ToolBar"},
    {.name = "Shell.StatusBar"},
    {.name = "Shell.AddMenu"},
    {.name = "Shell.SettingsMenu"},
    {.name = "Shell.SparksDictionary"},
    {.name = "Panels", .seconds = 135},
    {.name = "Shell.Menus"},
    {.name = "Shell.Commands"},
    {.name = "Shell.Shortcuts"},
    {.name = "Shell.ElementTree"},
    {.name = "Shell.Notifications"},
    {.name = "Shell.FileNotices"},
    {.name = "Shell.Progress", .seconds = 4},
    {.name = "Shell.ProjectRebuild"},
    {.name = "Shell.AutosaveRestore"},
    {.name = "Shell.Settings"},
    {.name = "AssetWindows"},
    {.name = "MaterialWindow", .seconds = 3},
    {.name = "MaterialWindow.Edit", .seconds = 305, .scratchOnly = true},
    {.name = "MaterialWindow.Example", .seconds = 4},
    {.name = "NewMaterial", .seconds = 7, .scratchOnly = true},
    {.name = "NewAsset.StaticMesh", .seconds = 153, .scratchOnly = true},
    {.name = "NewAsset.SkeletalMesh", .seconds = 173, .scratchOnly = true},
    {.name = "NewAsset.SoundGraph", .seconds = 5, .scratchOnly = true},
    {.name = "NewAsset.TextureGraph", .scratchOnly = true},
    {.name = "NewAsset.SoundGraphPatch", .seconds = 2, .scratchOnly = true},
    {.name = "NewAsset.MaterialInstance", .seconds = 138, .scratchOnly = true},
    {.name = "NewAsset.MaterialFunctionInstance", .seconds = 64, .scratchOnly = true},
    {.name = "NewAsset.MaterialFunction", .seconds = 18, .scratchOnly = true},
    {.name = "NewAsset.MaterialLayer", .seconds = 9, .scratchOnly = true},
    {.name = "NewAsset.ControlMix", .scratchOnly = true},
    {.name = "NewAsset.ControlLfo", .scratchOnly = true},
    {.name = "NewAsset.ControlAdEnvelope", .scratchOnly = true},
    {.name = "NewAsset.ControlPatch", .scratchOnly = true},
    {.name = "NewAsset.AnimationBlend", .scratchOnly = true},
    {.name = "NewAsset.AnimationComposition", .seconds = 2, .scratchOnly = true},
    {.name = "NewAsset.IkRig", .scratchOnly = true},
    {.name = "NewAsset.InputAction", .scratchOnly = true},
    {.name = "NewAsset.InputContext", .scratchOnly = true},
    {.name = "NewAsset.HapticEffect", .scratchOnly = true},
    {.name = "SampleAssets", .scratchOnly = true, .needs = {"NewAsset.SoundGraph"}},
    {.name = "NewAssetQuestions", .seconds = 2, .scratchOnly = true},
    {.name = "Dialogs.OpenLevel"},
    {.name = "Dialogs.NewLevel"},
    {.name = "Dialogs.ImportContent"},
    {.name = "SaveContent"},
    {.name = "Projects", .scratchOnly = true},
    {.name = "NewProject", .scratchOnly = true},
    {.name = "AssetSource", .scratchOnly = true},
    {.name = "Tryout", .seconds = 45, .scratchOnly = true},
    {.name = "Level", .seconds = 20, .scratchOnly = true},
    {.name = "Level.Tryout",
     .seconds = 650,
     .scratchOnly = true,
     .needs = {"Level", "NewAsset.SoundGraph"}},
    {.name = "Level.Picture", .seconds = 10, .scratchOnly = true, .needs = {"Level"}},
    {.name = "Level.Viewport",
     .seconds = 400,
     .scratchOnly = true,
     .needs = {"Level", "NewAsset.SoundGraph"}},
    {.name = "AssetRefresh", .seconds = 200, .scratchOnly = true},
    {.name = "MissingReferences", .seconds = 2, .scratchOnly = true},
    {.name = "CurveCells", .seconds = 2, .scratchOnly = true},
    {.name = "UnsavedEdits", .seconds = 47, .scratchOnly = true},
    {.name = "Lighting", .seconds = 60, .scratchOnly = true},
    // 아직 재지 않아 Lighting의 값을 빌렸다.
    {.name = "Navigation", .seconds = 60, .scratchOnly = true},
    {.name = "LevelAssetMenu", .seconds = 13, .scratchOnly = true},
    {.name = "MeshPreview.StaticMesh", .seconds = 210, .scratchOnly = true},
    {.name = "MeshPreview.Import", .seconds = 2, .scratchOnly = true},
    {.name = "MeshPreview.SkeletalMesh",
     .seconds = 470,
     .scratchOnly = true,
     .needs = {"MeshPreview.Import"}},
    {.name = "Sample.AnimationGraph",
     .seconds = 72,
     .scratchOnly = true,
     .needs = {"MeshPreview.Import"}},
    {.name = "Sample.AnimationComposition",
     .seconds = 45,
     .scratchOnly = true,
     .needs = {"MeshPreview.Import"}},
    // 아직 재지 않아 Sample.AnimationComposition의 값을 빌렸다.
    {.name = "Sample.IkRig", .seconds = 45, .scratchOnly = true, .needs = {"MeshPreview.Import"}},
    {.name = "Sample.Font", .seconds = 15, .scratchOnly = true, .needs = {"MeshPreview.Import"}},
    {.name = "Sample.FontFace",
     .seconds = 15,
     .scratchOnly = true,
     .needs = {"MeshPreview.Import"}},
    {.name = "Preview.Texture", .seconds = 5, .scratchOnly = true},
    {.name = "Preview.TextureCube", .seconds = 5, .scratchOnly = true},
    {.name = "Preview.Material", .seconds = 50, .scratchOnly = true},
};

bool Matches(StringView name, StringView pattern) noexcept {
    if (pattern.EndsWith("*")) {
        return name.StartsWith(pattern.SliceBytes(0, pattern.ByteCount() - 1),
                               StringComparison::IgnoreAsciiCase);
    }

    return EqualsIgnoringAsciiCase(name, pattern);
}

} // namespace

Span<const ShellSelfTestCheck> ShellSelfTestChecks() noexcept {
    return Checks;
}

Result<void> ShellSelfTestPlan::Mark(StringView list, StringView option,
                                     Span<const ShellSelfTestCheck> checks, bool hasScratchProject,
                                     Array<bool>& marks) noexcept {
    StringView rest = list;
    for (bool more = true; more;) {
        const usize comma = rest.Find(",");
        more = comma != IndexNone;
        const StringView pattern = more ? rest.SliceBytes(0, comma) : rest;
        rest = more ? rest.SliceBytes(comma + 1, rest.ByteCount() - comma - 1) : StringView{};
        bool found = false;
        for (usize index = 0; index < checks.Size() && !pattern.IsEmpty(); ++index) {
            if ((hasScratchProject || !checks[index].scratchOnly) &&
                Matches(checks[index].name, pattern)) {
                marks[index] = true;
                found = true;
            }
        }

        if (!found) {
            Log::Error(LogEditorFramework,
                       "{Option} names no self-test check of this run: '{Name}' "
                       "(--self-test-list shows the names)",
                       option, pattern);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}

Result<ShellSelfTestPlan> ShellSelfTestPlan::Make(Allocator& allocator,
                                                  Span<const ShellSelfTestCheck> checks,
                                                  const ShellSelfTestOptions& options,
                                                  bool hasScratchProject) noexcept {
    using Made = Result<ShellSelfTestPlan>;
    ShellSelfTestPlan plan(allocator, checks);
    Array<bool> wanted(allocator);
    Array<bool> skipped(allocator);
    if (!plan.states_.TryResize(checks.Size()) || !wanted.TryResize(checks.Size()) ||
        !skipped.TryResize(checks.Size())) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < checks.Size(); ++index) {
        wanted[index] = options.only.IsEmpty() && (hasScratchProject || !checks[index].scratchOnly);
        skipped[index] = false;
    }

    if (!options.only.IsEmpty()) {
        if (auto marked = Mark(options.only, "--self-test-only", checks, hasScratchProject, wanted);
            !marked) {
            return Made::Failure(marked.Error());
        }
    }

    if (!options.skip.IsEmpty()) {
        if (auto marked =
                Mark(options.skip, "--self-test-skip", checks, hasScratchProject, skipped);
            !marked) {
            return Made::Failure(marked.Error());
        }
    }

    for (usize index = 0; index < checks.Size(); ++index) {
        plan.states_[index] = wanted[index] && !skipped[index] ? State::Chosen : State::Left;
    }

    if (auto added = plan.AddNeeds(skipped.View()); !added) {
        return Made::Failure(added.Error());
    }

    if (plan.ChosenCount() == 0) {
        Log::Error(LogEditorFramework, "The self-test options leave no check to run");
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    if (!options.part.IsEmpty()) {
        if (auto kept = plan.KeepPart(allocator, options.part); !kept) {
            return Made::Failure(kept.Error());
        }
    }

    return Made::Success(Move(plan));
}

Result<void> ShellSelfTestPlan::AddNeeds(Span<const bool> skipped) noexcept {
    // 기대는 것은 표에서 더 앞에 있으므로 뒤에서 한 번 훑으면 된다.
    for (usize left = checks_.Size(); left > 0; --left) {
        const ShellSelfTestCheck& check = checks_[left - 1];
        for (const StringView need : check.needs) {
            if (states_[left - 1] == State::Left || need.IsEmpty()) {
                continue;
            }

            const usize needed = Find(need);
            if (needed >= left - 1) {
                Log::Error(LogEditorFramework,
                           "The self-test check {Name} needs {Needed}, which is not before it",
                           check.name, need);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            if (skipped[needed]) {
                Log::Error(LogEditorFramework,
                           "The self-test check {Name} needs {Needed}, which --self-test-skip "
                           "leaves out",
                           check.name, need);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            states_[needed] = State::Chosen;
        }
    }

    return Result<void>::Success();
}

Result<void> ShellSelfTestPlan::KeepPart(Allocator& allocator, StringView part) noexcept {
    const auto fail = [part](StringView why) noexcept {
        Log::Error(LogEditorFramework, "--self-test-part={Part} cannot be used: {Why}", part, why);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    };
    const usize slash = part.Find("/");
    if (slash == IndexNone) {
        return fail("write it as 1/3");
    }

    const auto number = TryParseUInt32(part.SliceBytes(0, slash));
    const auto count = TryParseUInt32(part.SliceBytes(slash + 1, part.ByteCount() - slash - 1));
    if (!number || !count || number.Value() == 0 || number.Value() > count.Value()) {
        return fail("the first number goes from 1 to the second");
    }

    if (count.Value() > checks_.Size()) {
        return fail("there are more parts than checks");
    }

    // runs는 몫마다 검사마다 도는지의 표다. 싼 준비는 여러 몫이 함께 돈다.
    const usize parts = count.Value();
    const usize size = checks_.Size();
    Array<bool> runs(allocator);
    Array<uint32> loads(allocator);
    Array<bool> placed(allocator);
    Array<bool> group(allocator);
    if (!runs.TryResize(parts * size) || !loads.TryResize(parts) || !placed.TryResize(size) ||
        !group.TryResize(size)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (bool& run : runs) {
        run = false;
    }

    for (uint32& load : loads) {
        load = 0;
    }

    // 몫 at에 검사 index와 그것이 기대는 것을 더할 때 늘어나는 시간이다. take가 참이면 정말 넣는다.
    const auto add = [&](usize at, usize index, bool take) noexcept {
        for (bool& member : group) {
            member = false;
        }

        uint32 cost = 0;
        group[index] = true;
        // 기대는 것은 더 앞에 있다.
        for (usize left = index + 1; left > 0; --left) {
            if (!group[left - 1]) {
                continue;
            }

            for (const StringView need : checks_[left - 1].needs) {
                if (!need.IsEmpty()) {
                    group[Find(need)] = true;
                }
            }

            bool& run = runs[at * size + left - 1];
            cost += run ? 0 : checks_[left - 1].seconds;
            run = run || take;
        }

        return cost;
    };
    for (usize index = 0; index < size; ++index) {
        placed[index] = states_[index] == State::Left;
    }

    for (;;) {
        // 남은 것 가운데 가장 오래 걸리는 것이다. 같으면 앞의 것이다.
        usize longest = size;
        for (usize index = 0; index < size; ++index) {
            if (!placed[index] &&
                (longest == size || checks_[index].seconds > checks_[longest].seconds)) {
                longest = index;
            }
        }

        if (longest == size) {
            break;
        }

        placed[longest] = true;
        usize best = 0;
        for (usize at = 0; at < parts; ++at) {
            // 이미 다른 검사의 준비로 도는 몫이 있으면 거기에 둔다.
            if (runs[at * size + longest]) {
                best = at;
                break;
            }

            if (loads[at] + add(at, longest, false) < loads[best] + add(best, longest, false)) {
                best = at;
            }
        }

        loads[best] += add(best, longest, true);
    }

    const usize mine = number.Value() - 1;
    for (usize index = 0; index < size; ++index) {
        states_[index] = runs[mine * size + index] ? State::Chosen : State::Left;
    }

    return ChosenCount() != 0 ? Result<void>::Success() : fail("this part has no check to run");
}

usize ShellSelfTestPlan::Find(StringView name) const noexcept {
    for (usize index = 0; index < checks_.Size(); ++index) {
        if (checks_[index].name == name) {
            return index;
        }
    }

    return checks_.Size();
}

bool ShellSelfTestPlan::Begin(StringView name) noexcept {
    const usize index = Find(name);
    if (index == checks_.Size()) {
        Log::Error(LogEditorFramework, "The self-test check {Name} is not in the check table",
                   name);
        hasUnknown_ = true;
        return false;
    }

    if (states_[index] == State::Left) {
        return false;
    }

    states_[index] = State::Done;
    Log::Info(LogEditorFramework, "Self-test check: {Name}", name);
    return true;
}

bool ShellSelfTestPlan::IsChosen(StringView name) const noexcept {
    const usize index = Find(name);
    return index < checks_.Size() && states_[index] != State::Left;
}

bool ShellSelfTestPlan::Finish() const noexcept {
    bool finished = !hasUnknown_;
    for (usize index = 0; index < checks_.Size(); ++index) {
        if (states_[index] == State::Chosen) {
            Log::Error(LogEditorFramework, "The self-test check {Name} was chosen but did not run",
                       checks_[index].name);
            finished = false;
        }
    }

    return finished;
}

void ShellSelfTestPlan::LogChosen() const noexcept {
    for (usize index = 0; index < checks_.Size(); ++index) {
        if (states_[index] != State::Left) {
            Log::Info(LogEditorFramework, "Self-test check {Name}: about {Seconds} s",
                      checks_[index].name, checks_[index].seconds);
        }
    }

    Log::Info(LogEditorFramework, "Self-test checks: {Count} of {Total}, about {Seconds} s",
              ChosenCount(), checks_.Size(), ChosenSeconds());
}

usize ShellSelfTestPlan::ChosenCount() const noexcept {
    usize count = 0;
    for (const State state : states_) {
        count += state != State::Left ? 1 : 0;
    }

    return count;
}

uint32 ShellSelfTestPlan::ChosenSeconds() const noexcept {
    uint32 seconds = 0;
    for (usize index = 0; index < checks_.Size(); ++index) {
        seconds += states_[index] != State::Left ? checks_[index].seconds : 0;
    }

    return seconds;
}

} // namespace rocks::editor
