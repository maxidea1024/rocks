#include "ProjectSettingsView.h"

#include "../SampleNames.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/NumberText.h>
#include <Core/Text/StringBuilder.h>
#include <PlatformWindow/Clipboard.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Layout/ExpandableArea.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/Splitter.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Scrolling/ScrollView.h>

namespace rocks::ui::gallery {

namespace {

constexpr LogCategory LogSettings{"UiDemo.ProjectSettings"};
// 속성 줄 안 작은 아이콘(되돌리기·배열 추가·비우기)의 크기다.
constexpr Vec2 SettingsIconSize{12, 12};
// 모든 설정 보기의 제목·설명, 빈 지도 덮어쓰기 값이다.
constexpr StringView AllSettingsTitle = "All Settings";
constexpr StringView AllSettingsDescription = "Browse all showcase settings.";
constexpr StringView MapOverrideEmptyValue = "None";
// 검색이 한 번에 거르는 설정 묶음 수의 상한이다(넘으면 거르지 않고 경고).
constexpr usize MaxSettingsGroups = 64;
// 다른 묶음 안에 접어 넣는 묶음이다(UE Maps & Modes의 Selected GameMode).
constexpr StringView NestedSettingsGroup = "Selected Game Director";

// 실패한 결과를 원인과 함께 경고한다(버리지 않는다 — 조용한 실패 금지).
template <typename T>
void WarnSettings(const Result<T>& result, StringView action) noexcept {
    if (!result) {
        Log::Warning(LogSettings, "Project Settings could not {Action}: {Error}", action,
                     ErrorCodeName(result.Error()));
    }
}

// 아이콘 하나만 든 작은 버튼이다(UE PropertyCustomizationHelpers MakeAddButton·MakeEmptyButton
// 모양). 아이콘은 누름을 버튼에 넘긴다. 할당·brush 실패는 그 오류다.
Result<SharedPtr<Button>> MakeIconButton(Allocator& allocator, VectorImageKey icon) noexcept {
    auto button = SharedPtr<Button>::TryMake(allocator, allocator);
    auto image = SharedPtr<Frame>::TryMake(allocator, allocator);
    if (!button) {
        return Result<SharedPtr<Button>>::Failure(button.Error());
    }

    if (!image) {
        return Result<SharedPtr<Button>>::Failure(image.Error());
    }

    image.Value()->SetDesiredSize(SettingsIconSize);
    image.Value()->SetVisibility(Visibility::HitTestInvisible);
    auto built = image.Value()->SetStyleBrush(
        StyleBrush::Svg(icon, SettingsIconSize, ThemeSlot::Foreground));
    if (built) {
        built = button.Value()->Construct({.content = image.Value(),
                                           .style = SimpleButtonStyle(),
                                           .horizontalAlignment = StackAlignment::Center,
                                           .verticalAlignment = StackAlignment::Center});
    }

    return built ? Result<SharedPtr<Button>>::Success(button.Value())
                 : Result<SharedPtr<Button>>::Failure(built.Error());
}

enum class FieldKind : uint8 {
    Text,
    Check,
    Choice,
    Number,
    SignedInteger,
    PositiveInteger,
    Array
};

struct FieldSpec {
    StringView group;
    StringView name;
    StringView value;
    FieldKind kind;
    Span<const StringView> choices{};
};
struct SectionSpec {
    StringView category;
    StringView name;
    StringView description;
    Span<const FieldSpec> fields;
};

constexpr StringView GameDirectors[] = {"GameDirector", "PF_GameDirector", "None"};
constexpr StringView Maps[] = {"Minimal_Default", "MainMenu", "None"};
constexpr StringView Instances[] = {"GameInstance", "PF_GameInstance", "None"};
constexpr StringView TwoPlayerLayouts[] = {"Horizontal", "Vertical"};
constexpr StringView ThreePlayerLayouts[] = {"Favor Top", "Favor Bottom", "Vertical", "Horizontal"};
constexpr StringView FourPlayerLayouts[] = {"Grid", "Vertical", "Horizontal"};
constexpr StringView BuildModes[] = {"Development", "Debug", "Shipping"};
constexpr StringView Quality[] = {"Default", "Low", "Medium", "High", "Epic"};
constexpr StringView Renderer[] = {"Deferred", "Forward", "Mobile"};
constexpr StringView Compression[] = {"Default", "Fast", "High Quality"};
constexpr StringView CookRules[] = {"Default", "Never Cook", "Always Cook"};

constexpr FieldSpec Description[] = {
    {"About", "Project Name", "Rocks Sample", FieldKind::Text},
    {"About", "Project Version", "1.0.0", FieldKind::Text},
    {"About", "Company Name", "Rocks Studio", FieldKind::Text},
    {"Description", "Description", "A sample project", FieldKind::Text},
};
constexpr FieldSpec MapsModes[] = {
    {"Default Modes", "Default Game Director", "GameDirector", FieldKind::Choice, GameDirectors},
    {"Selected Game Director", "Default Pawn Class", "Pawn", FieldKind::Text},
    {"Selected Game Director", "Game HUD Class", "GameHud", FieldKind::Text},
    {"Selected Game Director", "Player Controller Class", "PlayerController", FieldKind::Text},
    {"Default Maps", "Editor Startup Map", "Minimal_Default", FieldKind::Choice, Maps},
    {"Default Maps", "Editor Template Map Overrides", "0", FieldKind::Array},
    {"Default Maps", "Game Default Map", "Minimal_Default", FieldKind::Choice, Maps},
    {"Default Maps", "Server Default Map", "Minimal_Default", FieldKind::Choice, Maps},
    {"Local Multiplayer", "Use Splitscreen", "True", FieldKind::Check},
    {"Local Multiplayer", "Two Player Splitscreen Layout", "Horizontal", FieldKind::Choice,
     TwoPlayerLayouts},
    {"Local Multiplayer", "Three Player Splitscreen Layout", "Favor Top", FieldKind::Choice,
     ThreePlayerLayouts},
    {"Local Multiplayer", "Four Player Splitscreen Layout", "Grid", FieldKind::Choice,
     FourPlayerLayouts},
    {"Game Instance", "Game Instance Class", "GameInstance", FieldKind::Choice, Instances},
};
constexpr FieldSpec Packaging[] = {
    {"Project", "Build Configuration", "Development", FieldKind::Choice, BuildModes},
    {"Project", "Full Rebuild", "False", FieldKind::Check},
    {"Packaging", "Use Pak File", "True", FieldKind::Check},
    {"Packaging", "Compress Packages", "True", FieldKind::Check},
    {"Packaging", "Staging Directory", "Builds", FieldKind::Text},
};
constexpr FieldSpec Hardware[] = {
    {"Target Hardware", "Hardware Class", "Desktop", FieldKind::Text},
    {"Target Hardware", "Default Graphics", "High", FieldKind::Choice, Quality},
    {"Target Hardware", "Ray Tracing", "False", FieldKind::Check},
};
constexpr FieldSpec Assets[] = {
    {"Asset Manager", "Primary Asset Type", "Map", FieldKind::Text},
    {"Asset Manager", "Only Cook Production Assets", "False", FieldKind::Check},
    {"Rules", "Cook Rule", "Default", FieldKind::Choice, CookRules},
    {"Rules", "Priority", "0", FieldKind::SignedInteger},
};
constexpr FieldSpec General[] = {
    {"General Settings", "Use Fixed Frame Rate", "False", FieldKind::Check},
    {"General Settings", "Fixed Frame Rate", "60.0", FieldKind::Number},
    {"Framerate", "Smooth Frame Rate", "True", FieldKind::Check},
    {"Framerate", "Maximum Frame Rate", "120.0", FieldKind::Number},
};
constexpr FieldSpec Input[] = {
    {"Input", "Enable Mouse Smoothing", "True", FieldKind::Check},
    {"Input", "Default Mouse Sensitivity", "1.0", FieldKind::Number},
    {"Viewport", "Capture Mouse on Launch", "True", FieldKind::Check},
    {"Viewport", "Default Mouse Cursor", "Default", FieldKind::Text},
};
constexpr FieldSpec Rendering[] = {
    {"Rendering", "Rendering Path", "Deferred", FieldKind::Choice, Renderer},
    {"Rendering", "Enable Ray Tracing", "False", FieldKind::Check},
    {"Lighting", "Generate Mesh Distance Fields", "True", FieldKind::Check},
    {"Lighting", "Dynamic Global Illumination", "High", FieldKind::Choice, Quality},
    {"Postprocessing", "Default Exposure", "True", FieldKind::Check},
};
constexpr FieldSpec Audio[] = {
    {"Audio", "Sample Rate", "48000", FieldKind::PositiveInteger},
    {"Audio", "Number of Channels", "64", FieldKind::PositiveInteger},
    {"Audio", "Enable Audio Mixer", "True", FieldKind::Check},
    {"Compression", "Compression Quality", "Default", FieldKind::Choice, Compression},
};
constexpr FieldSpec Windows[] = {
    {"Targeted RHIs", "DirectX 12", "True", FieldKind::Check},
    {"Targeted RHIs", "Vulkan", "False", FieldKind::Check},
    {"Audio", "Audio Sample Rate", "48000", FieldKind::PositiveInteger},
};
constexpr FieldSpec Android[] = {
    {"APK Packaging", "Package Name", "com.example.rocks", FieldKind::Text},
    {"APK Packaging", "Minimum SDK Version", "26", FieldKind::PositiveInteger},
    {"Build", "Support Vulkan", "True", FieldKind::Check},
    {"Build", "Support OpenGL ES", "False", FieldKind::Check},
};
constexpr FieldSpec Browser[] = {
    {"Content Browser", "Show Engine Content", "False", FieldKind::Check},
    {"Content Browser", "Show Plugin Content", "False", FieldKind::Check},
    {"Thumbnails", "Thumbnail Size", "Medium", FieldKind::Choice, Quality},
};
constexpr FieldSpec Effects[] = {
    {"Effects", "Enable Effect Systems", "True", FieldKind::Check},
    {"Scalability", "Default Effect Quality", "High", FieldKind::Choice, Quality},
    {"Scalability", "Maximum Instances", "1024", FieldKind::PositiveInteger},
};
constexpr SectionSpec Sections[] = {
    {"Project", "Description", "Information about this project.", Description},
    {"Project", "Maps & Modes", "Default maps, game directors and local multiplayer settings.",
     MapsModes},
    {"Project", "Packaging", "Settings for building and packaging the project.", Packaging},
    {"Project", "Target Hardware", "Choose the target hardware and graphics settings.", Hardware},
    {"Game", "Asset Manager", "Configure primary assets and their rules.", Assets},
    {"Engine", "General Settings", "General engine and frame rate settings.", General},
    {"Engine", "Input", "Configure input and viewport behavior.", Input},
    {"Engine", "Rendering", "Configure rendering and lighting defaults.", Rendering},
    {"Engine", "Audio", "Configure audio output and compression.", Audio},
    {"Platforms", "Windows", "Settings for the Windows platform.", Windows},
    {"Platforms", "Android", "Settings for the Android platform.", Android},
    {"Plugins", "Content Browser", "Content browser presentation settings.", Browser},
    {"Plugins", "Effects", "Effect system and scalability settings.", Effects},
};
constexpr usize InitialSection = 1;

Result<SharedPtr<Element>> MakeRow(Allocator& allocator, const SharedPtr<Element>& label,
                                   const SharedPtr<Element>& value) noexcept {
    auto row = SharedPtr<HorizontalStack>::TryMake(allocator, allocator);
    auto outer = SharedPtr<VerticalStack>::TryMake(allocator, allocator);
    auto vertical = SharedPtr<Frame>::TryMake(allocator, allocator);
    auto horizontal = SharedPtr<Frame>::TryMake(allocator, allocator);
    if (const ErrorCode failed = FirstError(row, outer, vertical, horizontal);
        failed != ErrorCode::None) {
        return Result<SharedPtr<Element>>::Failure(failed);
    }

    vertical.Value()->SetDesiredSize({1, 0});
    horizontal.Value()->SetDesiredSize({0, 1});
    auto ready = vertical.Value()->SetStyleBrush(StyleBrush::Color(ThemeSlot::Recessed));
    if (ready) {
        ready = horizontal.Value()->SetStyleBrush(StyleBrush::Color(ThemeSlot::Recessed));
    }

    if (ready) {
        ready = row.Value()->TryAddSlot(label, {.rule = StackSizeRule::Fill,
                                                .weight = 0.45f,
                                                .before = 10,
                                                .after = 5,
                                                .crossBefore = 3,
                                                .crossAfter = 3,
                                                .alignment = StackAlignment::Center});
    }

    if (ready) {
        ready = row.Value()->TryAddSlot(vertical.Value(), {});
    }

    if (ready) {
        ready = row.Value()->TryAddSlot(value, {.rule = StackSizeRule::Fill,
                                                .weight = 0.55f,
                                                .before = 6,
                                                .after = 8,
                                                .crossBefore = 3,
                                                .crossAfter = 3,
                                                .alignment = StackAlignment::Center});
    }

    if (ready) {
        ready = outer.Value()->TryAddSlot(row.Value(), {});
    }

    if (ready) {
        ready = outer.Value()->TryAddSlot(horizontal.Value(), {});
    }

    return ready ? Result<SharedPtr<Element>>::Success(outer.Value())
                 : Result<SharedPtr<Element>>::Failure(ready.Error());
}

} // namespace

ProjectSettingsView::ProjectSettingsView(Allocator& allocator, GalleryContext& context,
                                         SharedPtr<TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), context_(context), shaper_(Move(shaper)),
      sections_(allocator), sectionHeaders_(allocator), navigation_(allocator), fields_(allocator),
      groups_(allocator), query_(allocator) {
}

Result<void> ProjectSettingsView::Initialize() noexcept {
    const Platform clipboard{.readClipboardText = &platform::ReadClipboardText,
                             .writeClipboardText = &platform::WriteClipboardText};
    auto root = SharedPtr<Splitter>::TryMake(allocator_, allocator_);
    auto left = SharedPtr<VerticalStack>::TryMake(allocator_, allocator_);
    auto right = SharedPtr<VerticalStack>::TryMake(allocator_, allocator_);
    auto navScroll = SharedPtr<ScrollView>::TryMake(allocator_, allocator_);
    auto detailScroll = SharedPtr<ScrollView>::TryMake(allocator_, allocator_);
    auto nav = SharedPtr<VerticalStack>::TryMake(allocator_, allocator_);
    auto body = SharedPtr<VerticalStack>::TryMake(allocator_, allocator_);
    auto search = SharedPtr<SearchBox>::TryMake(allocator_, allocator_, shaper_, clipboard);
    auto heading = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
    auto title = MakeText(context_, "Project - Maps & Modes", LargeFont);
    auto description = MakeText(context_, "", SmallFont, ColorRef::FromTheme(ThemeSlot::White25));
    auto notice = MakeText(context_, "Showcase settings - changes are not saved to a project.",
                           SmallFont, ColorRef::FromTheme(ThemeSlot::White25));
    auto empty = MakeText(context_, "No matching settings", NormalFont,
                          ColorRef::FromTheme(ThemeSlot::White25));
    auto import = MakeTextButton(context_, "Import...", SimpleButtonStyle());
    auto exportButton = MakeTextButton(context_, "Export...", SimpleButtonStyle());
    if (const ErrorCode failed =
            FirstError(root, left, right, navScroll, detailScroll, nav, body, search, heading,
                       title, description, notice, empty, import, exportButton);
        failed != ErrorCode::None) {
        return Result<void>::Failure(failed);
    }

    title_ = title.Value();
    description_ = description.Value();
    noResults_ = empty.Value();
    search_ = search.Value();
    detailScroll_ = detailScroll.Value();
    import.Value()->SetEnabled(false);
    exportButton.Value()->SetEnabled(false);
    auto ready = Result<void>::Success();
    if (ready) {
        ready = search_->Initialize({.hint = "Search",
                                     .fontSize = NormalFontSize,
                                     .delayChanges = false,
                                     .onTextChanged = Delegate<void(StringView)>::CreateLambda(
                                         [this](StringView query) noexcept { Filter(query); })});
    }

    if (ready) {
        ready = heading.Value()->TryAddSlot(title_, Fill(1));
    }

    if (ready) {
        ready = heading.Value()->TryAddSlot(exportButton.Value(), {.before = 6});
    }

    if (ready) {
        ready = heading.Value()->TryAddSlot(import.Value(), {.before = 4});
    }

    if (ready) {
        ready = right.Value()->TryAddSlot(
            search_, {.before = 8, .after = 8, .crossBefore = 8, .crossAfter = 8});
    }

    if (ready) {
        ready = right.Value()->TryAddSlot(
            heading.Value(), {.before = 4, .after = 3, .crossBefore = 10, .crossAfter = 8});
    }

    if (ready) {
        ready =
            right.Value()->TryAddSlot(description_, {.before = 3, .after = 6, .crossBefore = 10});
    }

    if (ready) {
        ready =
            right.Value()->TryAddSlot(notice.Value(), {.before = 4, .after = 8, .crossBefore = 10});
    }

    // 모든 페이지를 한 번 만들어 전환과 검색에도 편집값을 보존한다.
    StringView category;
    for (usize s = 0; ready && s < sizeof(Sections) / sizeof(Sections[0]); ++s) {
        const SectionSpec& spec = Sections[s];
        if (category != spec.category) {
            category = spec.category;
            auto label = MakeText(context_, category, LargeFont);
            if (!label) {
                return Result<void>::Failure(label.Error());
            }

            ready = nav.Value()->TryAddSlot(label.Value(),
                                            {.before = 12, .after = 4, .crossBefore = 8});
        }

        auto button = MakeTextButton(context_, spec.name, SimpleButtonStyle());
        auto frame = SharedPtr<Frame>::TryMake(allocator_, allocator_);
        auto section = SharedPtr<VerticalStack>::TryMake(allocator_, allocator_);
        if (const ErrorCode failed = FirstError(button, frame, section);
            failed != ErrorCode::None) {
            return Result<void>::Failure(failed);
        }

        button.Value()->SetOnClicked(Delegate<void()>::CreateLambda(
            [this, s]() noexcept { SelectSection(static_cast<int32>(s)); }));
        if (ready) {
            ready = frame.Value()->SetStyleBrush(StyleBrush::None());
        }

        if (ready) {
            ready = frame.Value()->TryAddChild(button.Value());
        }

        if (ready) {
            ready = nav.Value()->TryAddSlot(frame.Value(), {.crossBefore = 10, .crossAfter = 4});
        }

        if (ready) {
            ready = navigation_.TryPushBack(frame.Value());
        }

        if (ready) {
            ready = sections_.TryPushBack(section.Value());
        }

        StringBuilder<> sectionName(allocator_);
        if (ready) {
            ready = sectionName.TryAppendFormat("{} - {}", spec.category, spec.name);
        }

        auto sectionTitle = MakeText(context_, sectionName.View(), NormalBoldFont);
        if (!sectionTitle) {
            return Result<void>::Failure(sectionTitle.Error());
        }

        if (ready) {
            ready = sectionHeaders_.TryPushBack(sectionTitle.Value());
        }

        if (ready) {
            ready = section.Value()->TryAddSlot(sectionTitle.Value(),
                                                {.before = 10, .after = 5, .crossBefore = 10});
        }

        if (ready) {
            ready = body.Value()->TryAddSlot(section.Value(), {.after = 8});
        }

        StringView groupName;
        SharedPtr<VerticalStack> groupBody;
        usize groupIndex = 0;
        for (const FieldSpec& field : spec.fields) {
            if (!ready) {
                break;
            }

            if (groupName != field.group) {
                groupName = field.group;
                const bool nested = groupName == NestedSettingsGroup && s == InitialSection;
                SharedPtr<VerticalStack> parentBody = nested ? groupBody : section.Value();
                const int32 parentIndex = nested ? static_cast<int32>(groupIndex) : -1;
                auto group = SharedPtr<ExpandableArea>::TryMake(allocator_, allocator_, shaper_);
                auto bodyResult = SharedPtr<VerticalStack>::TryMake(allocator_, allocator_);
                auto groupTitle = MakeText(context_, groupName, SmallBoldFont);
                if (const ErrorCode failed = FirstError(group, bodyResult, groupTitle);
                    failed != ErrorCode::None) {
                    return Result<void>::Failure(failed);
                }

                groupBody = bodyResult.Value();
                ready =
                    group.Value()->Initialize({.header = groupTitle.Value(),
                                               .body = groupBody,
                                               .initiallyCollapsed = false,
                                               .animate = false,
                                               .border = StyleBrush::Color(ThemeSlot::Header),
                                               .bodyBrush = StyleBrush::Color(ThemeSlot::Panel)});
                groupIndex = groups_.Size();
                if (ready) {
                    ready = groups_.TryPushBack({groupName, s, group.Value(), true, parentIndex});
                }

                if (ready) {
                    ready = parentBody->TryAddSlot(
                        group.Value(), {.before = 2, .crossBefore = nested ? 10.0f : 0.0f});
                }
            }

            auto name = MakeText(context_, field.name, NormalFont,
                                 ColorRef::FromTheme(ThemeSlot::Foreground));
            auto valueRow = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
            auto reset = MakeIconButton(allocator_, icons::ResetToDefault);
            if (const ErrorCode failed = FirstError(name, valueRow, reset);
                failed != ErrorCode::None) {
                return Result<void>::Failure(failed);
            }

            name.Value()->SetClipToBounds(true);
            SharedPtr<Element> control;
            if (field.kind == FieldKind::Check) {
                auto check = SharedPtr<CheckBox>::TryMake(allocator_, allocator_);
                if (!check) {
                    return Result<void>::Failure(check.Error());
                }

                const CheckState initial =
                    field.value == "True" ? CheckState::Checked : CheckState::Unchecked;
                ready = check.Value()->SetState(initial);
                if (field.name == "Use Splitscreen") {
                    splitscreen_ = check.Value();
                }

                reset.Value()->SetOnClicked(Delegate<void()>::CreateLambda(
                    [this, check = check.Value(), initial]() noexcept {
                        WarnSettings(check->SetState(initial), "reset a check box");
                        UpdateSplitControls();
                    }));
                control = check.Value();
            } else if (field.kind == FieldKind::Choice) {
                auto combo = SharedPtr<TextComboBox>::TryMake(allocator_, allocator_, shaper_);
                if (!combo) {
                    return Result<void>::Failure(combo.Error());
                }

                int32 initial = 0;
                for (usize i = 0; i < field.choices.Size(); ++i) {
                    if (field.choices[i] == field.value) {
                        initial = static_cast<int32>(i);
                    }
                }

                ready = combo.Value()->Initialize({.options = field.choices, .selected = initial});
                if (field.group == "Default Maps") {
                    auto thumbnail = SharedPtr<Frame>::TryMake(allocator_, allocator_);
                    if (!thumbnail) {
                        return Result<void>::Failure(thumbnail.Error());
                    }

                    thumbnail.Value()->SetDesiredSize({30, 30});
                    if (ready) {
                        ready = thumbnail.Value()->SetStyleBrush(
                            StyleBrush::Svg(VectorImageKey::FromPath("UiDemo/Browser/Level"),
                                            {24, 24}, ThemeSlot::Foreground));
                    }

                    if (ready) {
                        ready = valueRow.Value()->TryAddSlot(thumbnail.Value(), {.after = 6});
                    }
                }

                if (field.name == "Two Player Splitscreen Layout") {
                    splitLayouts_[0] = combo.Value();
                }

                if (field.name == "Three Player Splitscreen Layout") {
                    splitLayouts_[1] = combo.Value();
                }

                if (field.name == "Four Player Splitscreen Layout") {
                    splitLayouts_[2] = combo.Value();
                }

                reset.Value()->SetOnClicked(
                    Delegate<void()>::CreateLambda([combo = combo.Value(), initial]() noexcept {
                        WarnSettings(combo->Select(initial), "reset a choice");
                    }));
                control = combo.Value();
            } else if (field.kind == FieldKind::Number || field.kind == FieldKind::SignedInteger ||
                       field.kind == FieldKind::PositiveInteger) {
                auto spin = SharedPtr<SpinBox>::TryMake(allocator_, allocator_, shaper_, clipboard);
                if (!spin) {
                    return Result<void>::Failure(spin.Error());
                }

                const auto parsed = TryParseDouble(field.value);
                if (!parsed) {
                    Log::Error(LogSettings,
                               "The sample setting '{Name}' has a non-numeric value '{Value}'",
                               field.name, field.value);
                    return Result<void>::Failure(parsed.Error());
                }

                const double initial = parsed.Value();
                ready = spin.Value()->Initialize(NormalFontSize);

                if (ready && field.kind == FieldKind::SignedInteger) {
                    ready = spin.Value()->SetNumericKind(NumericKind::Int32);
                } else if (ready && field.kind == FieldKind::PositiveInteger) {
                    ready = spin.Value()->SetNumericKind(NumericKind::UInt32);
                    if (ready) {
                        ready = spin.Value()->SetValueRange(1.0, {});
                    }
                } else if (ready) {
                    ready = spin.Value()->SetValueRange(0.0, {});
                }

                if (ready) {
                    ready = spin.Value()->SetValue(initial);
                }

                reset.Value()->SetOnClicked(
                    Delegate<void()>::CreateLambda([spin = spin.Value(), initial]() noexcept {
                        WarnSettings(spin->SetValue(initial), "reset a number");
                    }));
                control = spin.Value();
            } else if (field.kind == FieldKind::Array) {
                auto array = SharedPtr<VerticalStack>::TryMake(allocator_, allocator_);
                auto arrayHeader = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
                auto count = MakeText(context_, "0 elements", SmallFont,
                                      ColorRef::FromTheme(ThemeSlot::Foreground));
                auto add = MakeIconButton(allocator_, icons::Plus);
                auto remove = MakeIconButton(allocator_, icons::Delete);
                if (const ErrorCode failed = FirstError(array, arrayHeader, count, add, remove);
                    failed != ErrorCode::None) {
                    return Result<void>::Failure(failed);
                }

                mapOverrideCount_ = count.Value();
                mapOverrideAdd_ = add.Value();
                mapOverrideRemove_ = remove.Value();
                add.Value()->SetOnClicked(Delegate<void()>::CreateLambda([this]() noexcept {
                    SetMapOverrideCount(mapOverrideSize_ < MapOverrideCapacity
                                            ? mapOverrideSize_ + 1
                                            : MapOverrideCapacity);
                }));
                // UE 배열 머리의 휴지통처럼 모든 원소를 지운다.
                remove.Value()->SetOnClicked(
                    Delegate<void()>::CreateLambda([this]() noexcept { SetMapOverrideCount(0); }));
                reset.Value()->SetOnClicked(
                    Delegate<void()>::CreateLambda([this]() noexcept { SetMapOverrideCount(0); }));
                if (ready) {
                    ready = arrayHeader.Value()->TryAddSlot(count.Value(), Fill(1));
                }

                if (ready) {
                    ready = arrayHeader.Value()->TryAddSlot(add.Value(), {.before = 4});
                }

                if (ready) {
                    ready = arrayHeader.Value()->TryAddSlot(remove.Value(), {.before = 4});
                }

                if (ready) {
                    ready = array.Value()->TryAddSlot(arrayHeader.Value(), {});
                }

                for (usize i = 0; i < MapOverrideCapacity && ready; ++i) {
                    auto text = SharedPtr<EditableTextBox>::TryMake(allocator_, allocator_, shaper_,
                                                                    clipboard, false);
                    if (!text) {
                        return Result<void>::Failure(text.Error());
                    }

                    ready = text.Value()->Initialize(MapOverrideEmptyValue, NormalFontSize);
                    text.Value()->SetVisibility(Visibility::Collapsed);
                    mapOverrideFields_[i] = text.Value();
                    if (ready) {
                        ready = array.Value()->TryAddSlot(text.Value(), {.before = 2});
                    }
                }

                SetMapOverrideCount(0);
                control = array.Value();
            } else {
                auto text = SharedPtr<EditableTextBox>::TryMake(allocator_, allocator_, shaper_,
                                                                clipboard, false);
                if (!text) {
                    return Result<void>::Failure(text.Error());
                }

                ready = text.Value()->Initialize(field.value, NormalFontSize);
                reset.Value()->SetOnClicked(Delegate<void()>::CreateLambda(
                    [text = text.Value(), value = field.value]() noexcept {
                        WarnSettings(text->Editor().SetText(value), "reset a text value");
                    }));
                control = text.Value();
            }

            if (ready) {
                ready = valueRow.Value()->TryAddSlot(
                    control, field.kind == FieldKind::Check ? Auto : Fill(1));
            }

            if (ready) {
                ready = valueRow.Value()->TryAddSlot(reset.Value(), {.before = 6});
            }

            auto row = MakeRow(allocator_, name.Value(), valueRow.Value());
            if (!row) {
                return Result<void>::Failure(row.Error());
            }

            if (ready) {
                ready = groupBody->TryAddSlot(row.Value(), {});
            }

            if (ready) {
                ready = fields_.TryPushBack({field.name, s, groupIndex, row.Value()});
            }
        }
    }

    auto all = MakeTextButton(context_, "All Settings", SimpleButtonStyle());
    auto allFrame = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    if (!all || !allFrame) {
        return Result<void>::Failure(!all ? all.Error() : allFrame.Error());
    }

    allNavigation_ = allFrame.Value();
    all.Value()->SetOnClicked(
        Delegate<void()>::CreateLambda([this]() noexcept { SelectSection(-1); }));
    if (ready) {
        ready = allNavigation_->TryAddChild(all.Value());
    }

    if (ready) {
        ready =
            left.Value()->TryAddSlot(allNavigation_, {.before = 8, .after = 4, .crossBefore = 8});
    }

    if (ready) {
        ready = navScroll.Value()->TryAddChild(nav.Value());
    }

    if (ready) {
        ready = left.Value()->TryAddSlot(navScroll.Value(), Fill(1));
    }

    if (ready) {
        ready = body.Value()->TryAddSlot(noResults_, {.before = 12, .crossBefore = 10});
    }

    if (ready) {
        ready = detailScroll.Value()->TryAddChild(body.Value());
    }

    if (ready) {
        ready = right.Value()->TryAddSlot(detailScroll.Value(), Fill(1));
    }

    if (ready) {
        ready = root.Value()->AddSlot(left.Value(), {.value = 0.23f, .minSize = 160});
    }

    if (ready) {
        ready = root.Value()->AddSlot(right.Value(), {.value = 0.77f, .minSize = 300});
    }

    if (ready) {
        ready = TryAddChild(root.Value());
    }

    if (!ready) {
        return ready;
    }

    root_ = root.Value();
    if (splitscreen_) {
        splitscreen_->SetOnChanged(Delegate<void(CheckState)>::CreateLambda(
            [this](CheckState) noexcept { UpdateSplitControls(); }));
        UpdateSplitControls();
    }

    SelectSection(static_cast<int32>(InitialSection));
    return Result<void>::Success();
}

void ProjectSettingsView::SelectSection(int32 section) noexcept {
    if (section < -1 || section >= static_cast<int32>(sections_.Size())) {
        return;
    }

    selected_ = section;
    if (search_) {
        WarnSettings(search_->SetText(""), "clear the search box");
    }

    StringBuilder<> title(allocator_);
    const auto titled = section < 0 ? title.TryAppend(AllSettingsTitle)
                                    : title.TryAppendFormat("{} - {}", Sections[section].category,
                                                            Sections[section].name);
    WarnSettings(titled, "build the section title");
    WarnSettings(context_.text.SetText(*title_, title.View(), LargeFont), "show the section title");
    WarnSettings(
        context_.text.SetText(*description_,
                              section < 0 ? AllSettingsDescription : Sections[section].description,
                              SmallFont),
        "show the section description");
    for (usize i = 0; i < navigation_.Size(); ++i) {
        WarnSettings(
            navigation_[i]->SetStyleBrush(i == static_cast<usize>(section)
                                              ? StyleBrush::Color(ThemeSlot::SelectInactive)
                                              : StyleBrush::None()),
            "highlight the selected section");
    }

    WarnSettings(allNavigation_->SetStyleBrush(section < 0
                                                   ? StyleBrush::Color(ThemeSlot::SelectInactive)
                                                   : StyleBrush::None()),
                 "highlight All Settings");
    for (const auto& label : sectionHeaders_) {
        label->SetVisibility(section < 0 ? Visibility::Visible : Visibility::Collapsed);
    }

    Filter("");
    if (detailScroll_) {
        WarnSettings(detailScroll_->SetScrollOffset(0), "scroll to the top");
    }
}

void ProjectSettingsView::Filter(StringView query) noexcept {
    if (!query_.TryAssign(query)) {
        Log::Warning(LogSettings, "Could not store settings search text");
        return;
    }

    const bool nowSearching = !query_.IsEmpty();
    usize matches = 0;
    bool visibleGroups[MaxSettingsGroups]{};
    bool visibleSections[sizeof(Sections) / sizeof(Sections[0])]{};
    if (groups_.Size() > sizeof(visibleGroups) / sizeof(visibleGroups[0])) {
        Log::Warning(LogSettings, "Too many settings groups to filter");
        return;
    }

    for (usize i = 0; i < groups_.Size(); ++i) {
        auto* area = ElementCast<ExpandableArea>(groups_[i].element.Get());
        if (area && nowSearching && !searching_) {
            groups_[i].expandedBeforeSearch = area->IsExpanded();
        }

        for (const FieldRow& field : fields_) {
            if (field.group != i) {
                continue;
            }

            bool groupMatches = false;
            for (int32 group = static_cast<int32>(i); group >= 0;
                 group = groups_[static_cast<usize>(group)].parent) {
                if (ContainsNameNoCase(groups_[static_cast<usize>(group)].name, query_.View())) {
                    groupMatches = true;
                    break;
                }
            }

            const bool show = (selected_ < 0 || field.section == static_cast<usize>(selected_)) &&
                              (ContainsNameNoCase(field.name, query_.View()) || groupMatches);
            field.element->SetVisibility(show ? Visibility::Visible : Visibility::Collapsed);
            visibleGroups[i] |= show;
            visibleSections[field.section] |= show;
            matches += show ? 1 : 0;
        }
    }

    for (usize i = groups_.Size(); i > 0; --i) {
        const usize index = i - 1;
        if (visibleGroups[index] && groups_[index].parent >= 0) {
            visibleGroups[static_cast<usize>(groups_[index].parent)] = true;
        }
    }

    for (usize i = 0; i < groups_.Size(); ++i) {
        auto* area = ElementCast<ExpandableArea>(groups_[i].element.Get());
        groups_[i].element->SetVisibility(visibleGroups[i] ? Visibility::Visible
                                                           : Visibility::Collapsed);
        if (area && nowSearching && visibleGroups[i]) {
            area->SetExpanded(true, false);
        } else if (area && !nowSearching && searching_) {
            area->SetExpanded(groups_[i].expandedBeforeSearch, false);
        }
    }

    for (usize i = 0; i < sections_.Size(); ++i) {
        const bool selected = selected_ < 0 || i == static_cast<usize>(selected_);
        const bool show = selected && (!nowSearching || visibleSections[i]);
        sections_[i]->SetVisibility(show ? Visibility::Visible : Visibility::Collapsed);
    }

    noResults_->SetVisibility(matches ? Visibility::Collapsed : Visibility::Visible);
    searching_ = nowSearching;
}

void ProjectSettingsView::SetMapOverrideCount(usize count) noexcept {
    const usize next = count < MapOverrideCapacity ? count : MapOverrideCapacity;
    for (usize i = 0; i < MapOverrideCapacity; ++i) {
        if (mapOverrideFields_[i]) {
            if (i >= next && i < mapOverrideSize_) {
                WarnSettings(mapOverrideFields_[i]->Editor().SetText(MapOverrideEmptyValue),
                             "clear a map override");
            }

            mapOverrideFields_[i]->SetVisibility(i < next ? Visibility::Visible
                                                          : Visibility::Collapsed);
        }
    }

    mapOverrideSize_ = next;

    if (mapOverrideAdd_) {
        mapOverrideAdd_->SetEnabled(next < MapOverrideCapacity);
    }

    if (mapOverrideRemove_) {
        mapOverrideRemove_->SetEnabled(next > 0);
    }

    if (!mapOverrideCount_) {
        return;
    }

    StringBuilder<> label(allocator_);
    const auto counted = label.TryAppendFormat("{} elements", mapOverrideSize_);
    WarnSettings(counted, "build the array count");
    if (counted) {
        WarnSettings(context_.text.SetText(*mapOverrideCount_, label.View(), SmallFont),
                     "show the array count");
    }
}

void ProjectSettingsView::UpdateSplitControls() noexcept {
    const bool enabled = splitscreen_ && splitscreen_->GetState() == CheckState::Checked;
    for (const auto& layout : splitLayouts_) {
        if (layout) {
            layout->SetEnabled(enabled);
        }
    }
}

int32 ProjectSettingsView::SelectedSection() const noexcept {
    return selected_;
}

SearchBox* ProjectSettingsView::Search() const noexcept {
    return search_.Get();
}

Vec2 ProjectSettingsView::ComputeDesiredSize(float scale) const noexcept {
    return root_ ? root_->ComputeDesiredSize(scale) : Vec2{};
}

Result<void> ProjectSettingsView::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    return root_ ? root_->ArrangeIfNeeded(geometry) : Result<void>::Success();
}

} // namespace rocks::ui::gallery
