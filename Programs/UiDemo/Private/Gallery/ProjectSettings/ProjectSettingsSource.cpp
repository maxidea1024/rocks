#include "ProjectSettingsSource.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/NumberText.h>
#include <Core/Text/StringBuilder.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>

namespace rocks::ui::gallery {

namespace {

constexpr LogCategory LogSettingsSource{"UiDemo.ProjectSettings"};
// 값 부품 글자 크기다(UE IDetailLayoutBuilder::GetDetailFont — Small 8).
constexpr float SettingsFontSize = SmallFontSize;
// 다른 묶음 안에 접어 넣는 묶음이다(UE Maps & Modes의 Selected GameMode).
constexpr StringView NestedSettingsGroup = "Selected Game Director";
// 분할 화면 배치 행을 켜고 끄는 속성이다(UE GameMapsSettings bUseSplitscreen — EditCondition).
constexpr StringView SplitscreenField = "Use Splitscreen";
constexpr StringView SplitLayoutFields[] = {"Two Player Splitscreen Layout",
                                            "Three Player Splitscreen Layout",
                                            "Four Player Splitscreen Layout"};
// 레벨 썸네일을 값 칸 앞에 두는 묶음이다(UE 자산 선택기 썸네일).
constexpr StringView MapGroup = "Default Maps";
constexpr VectorImageKey MapThumbnail = VectorImageKey::FromPath("UiDemo/Level");
constexpr Vec2 MapThumbnailSize{24, 24};
constexpr float MapThumbnailGap = 6.0f;
// 배열 속성 새 원소 글자와 원소 수 상한(키에 8 bit — 견본)이다. 붙여넣기 참·거짓 글자다.
constexpr StringView NewArrayElement = "None";
constexpr usize MaxArrayElements = 32;
constexpr StringView TrueText = "True";
constexpr StringView FalseText = "False";
// 키 구성이다: 섹션(위 32 bit) | 묶음(16–31) | 원소(8–15) | 속성(0–7).
constexpr uint32 SectionShift = 32;
constexpr uint32 GroupShift = 16;
constexpr uint32 ElementShift = 8;
constexpr uint64 FieldMask = 0xFF;
constexpr uint64 ElementMask = 0xFF;
constexpr uint64 GroupMask = 0xFFFF;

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
    {"Default Maps", "Editor Template Map Overrides", "", FieldKind::Array},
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
constexpr usize SectionTotal = sizeof(Sections) / sizeof(Sections[0]);
// 처음 고르는 섹션과 분할 화면 설정이 든 섹션(둘 다 Maps & Modes — 뜻이 달라 따로 둔다)이다.
constexpr int32 FirstSection = 1;
constexpr usize MapsModesSection = 1;
// 키 비트 폭 안에 든다(속성 8 bit·원소 8 bit·섹션 32 bit).
static_assert(sizeof(MapsModes) / sizeof(MapsModes[0]) < FieldMask, "Fields must fit the key");
static_assert(MaxArrayElements < ElementMask, "Array elements must fit the key");
static_assert(SectionTotal < (uint64{1} << 31), "Sections must leave bit 63 free");

uint64 SectionKey(usize section) noexcept {
    return (static_cast<uint64>(section) + 1) << SectionShift;
}

uint64 GroupKey(usize section, usize localGroup) noexcept {
    return SectionKey(section) | ((static_cast<uint64>(localGroup) + 1) << GroupShift);
}

uint64 FieldKeyOf(usize section, usize field) noexcept {
    return SectionKey(section) | (static_cast<uint64>(field) + 1);
}

uint64 ElementKey(usize section, usize field, usize element) noexcept {
    return FieldKeyOf(section, field) | ((static_cast<uint64>(element) + 1) << ElementShift);
}

int32 ChoiceIndex(const FieldSpec& spec, StringView value) noexcept {
    for (usize i = 0; i < spec.choices.Size(); ++i) {
        if (spec.choices[i] == value) {
            return static_cast<int32>(i);
        }
    }

    return 0;
}

bool IsSplitLayout(StringView name) noexcept {
    for (StringView layout : SplitLayoutFields) {
        if (layout == name) {
            return true;
        }
    }

    return false;
}

void WarnSource(const Result<void>& result, StringView action) noexcept {
    if (!result) {
        Log::Warning(LogSettingsSource, "Project Settings could not {Action}: {Error}", action,
                     ErrorCodeName(result.Error()));
    }
}

} // namespace

ProjectSettingsSource::ProjectSettingsSource(Allocator& allocator, SharedPtr<TextShaper> shaper,
                                             Platform platform) noexcept
    : allocator_(allocator), shaper_(Move(shaper)), platform_(platform), values_(allocator),
      sectionTitles_(allocator), sectionTitleTexts_(allocator), groups_(allocator),
      sectionGroupStart_(allocator), sectionFieldStart_(allocator), section_(FirstSection) {
}

Result<void> ProjectSettingsSource::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    for (usize s = 0; s < SectionTotal; ++s) {
        const SectionSpec& section = Sections[s];
        StringBuilder<> title(allocator_);
        String titleText(allocator_);
        auto built = title.TryAppendFormat("{} - {}", section.category, section.name);
        if (built) {
            built = titleText.TryAssign(title.View());
        }

        if (built) {
            built = sectionTitleTexts_.TryPushBack(Text::FromValue(titleText.View()));
        }

        if (built) {
            built = sectionTitles_.TryPushBack(Move(titleText));
        }

        if (built) {
            built = sectionGroupStart_.TryPushBack(groups_.Size());
        }

        if (built) {
            built = sectionFieldStart_.TryPushBack(values_.Size());
        }

        if (!built) {
            return built;
        }

        for (usize f = 0; f < section.fields.Size(); ++f) {
            const FieldSpec& spec = section.fields[f];
            FieldValue value(allocator_);
            value.check = spec.value == "True";
            value.choice = ChoiceIndex(spec, spec.value);
            if (spec.kind == FieldKind::Number || spec.kind == FieldKind::SignedInteger ||
                spec.kind == FieldKind::PositiveInteger) {
                const auto parsed = TryParseDouble(spec.value);
                if (!parsed) {
                    Log::Error(LogSettingsSource,
                               "The sample setting '{Name}' has a non-numeric value '{Value}'",
                               spec.name, spec.value);
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                value.number = parsed.Value();
            }

            if (auto text = value.text.TryAssign(spec.value); !text) {
                return text;
            }

            value.nameText = Text::FromValue(spec.name);
            if (auto stored = values_.TryPushBack(Move(value)); !stored) {
                return stored;
            }

            if (auto shown = UpdateDisplay(s, f); !shown) {
                return shown;
            }

            // 묶음을 찾거나 만든다(안 묶음은 앞 속성의 묶음 안 — UE Selected GameMode).
            usize group = groups_.Size();
            for (usize g = sectionGroupStart_[s]; g < groups_.Size(); ++g) {
                if (groups_[g].name == spec.group) {
                    group = g;
                }
            }

            if (group == groups_.Size()) {
                GroupInfo info(allocator_);
                info.name = spec.group;
                info.nameText = Text::FromValue(spec.group);
                info.section = s;
                if (spec.group == NestedSettingsGroup && f > 0) {
                    const StringView outer = section.fields[f - 1].group;
                    for (usize g = sectionGroupStart_[s]; g < groups_.Size(); ++g) {
                        if (groups_[g].name == outer) {
                            info.parent = static_cast<int32>(g);
                        }
                    }
                }

                if (auto stored = groups_.TryPushBack(Move(info)); !stored) {
                    return stored;
                }

                const int32 parent = groups_[group].parent;
                if (parent >= 0) {
                    auto listed = groups_[static_cast<usize>(parent)].children.TryPushBack(
                        GroupKey(s, group - sectionGroupStart_[s]));
                    if (!listed) {
                        return listed;
                    }
                }
            }

            if (auto listed = groups_[group].children.TryPushBack(FieldKeyOf(s, f)); !listed) {
                return listed;
            }
        }
    }

    initialized_ = true;
    return Result<void>::Success();
}

void ProjectSettingsSource::SetGrid(PropertyGrid* grid) noexcept {
    grid_ = grid;
}

Result<void> ProjectSettingsSource::SetSection(int32 section) noexcept {
    if (section < -1 || section >= static_cast<int32>(SectionTotal)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    section_ = section;
    return Result<void>::Success();
}

int32 ProjectSettingsSource::Section() const noexcept {
    return section_;
}

usize ProjectSettingsSource::SectionCount() noexcept {
    return SectionTotal;
}

StringView ProjectSettingsSource::SectionCategory(usize section) noexcept {
    return section < SectionTotal ? Sections[section].category : StringView{};
}

StringView ProjectSettingsSource::SectionName(usize section) noexcept {
    return section < SectionTotal ? Sections[section].name : StringView{};
}

StringView ProjectSettingsSource::SectionDescription(usize section) noexcept {
    return section < SectionTotal ? Sections[section].description : StringView{};
}

int32 ProjectSettingsSource::InitialSection() noexcept {
    return FirstSection;
}

bool ProjectSettingsSource::Decode(uint64 key, KeyParts& out) const noexcept {
    const uint64 sectionPart = key >> SectionShift;
    if (sectionPart == 0 || sectionPart > SectionTotal) {
        return false;
    }

    out = {};
    out.section = static_cast<usize>(sectionPart - 1);
    const uint64 group = (key >> GroupShift) & GroupMask;
    const uint64 element = (key >> ElementShift) & ElementMask;
    const uint64 field = key & FieldMask;
    if (group != 0) {
        const usize global = sectionGroupStart_[out.section] + static_cast<usize>(group - 1);
        const usize end =
            out.section + 1 < SectionTotal ? sectionGroupStart_[out.section + 1] : groups_.Size();
        if (element != 0 || field != 0 || global >= end) {
            return false;
        }

        out.group = global;
        return true;
    }

    if (field == 0) {
        return element == 0;
    }

    if (field > Sections[out.section].fields.Size()) {
        return false;
    }

    out.field = static_cast<usize>(field - 1);
    if (element != 0) {
        const FieldValue& value = values_[GlobalField(out.section, *out.field)];
        if (element > value.elements.Size()) {
            return false;
        }

        out.element = static_cast<usize>(element - 1);
    }

    return true;
}

usize ProjectSettingsSource::GlobalField(usize section, usize field) const noexcept {
    return sectionFieldStart_[section] + field;
}

bool ProjectSettingsSource::SplitscreenOn() const noexcept {
    const auto& fields = Sections[MapsModesSection].fields;
    for (usize f = 0; f < fields.Size(); ++f) {
        if (fields[f].name == SplitscreenField) {
            return values_[GlobalField(MapsModesSection, f)].check;
        }
    }

    return true;
}

bool ProjectSettingsSource::Differs(usize section, usize field) const noexcept {
    const FieldSpec& spec = Sections[section].fields[field];
    const FieldValue& value = values_[GlobalField(section, field)];
    switch (spec.kind) {
    case FieldKind::Text:
        return value.text.View() != spec.value;
    case FieldKind::Check:
        return value.check != (spec.value == "True");
    case FieldKind::Choice:
        return value.choice != ChoiceIndex(spec, spec.value);
    case FieldKind::Number:
    case FieldKind::SignedInteger:
    case FieldKind::PositiveInteger: {
        const auto parsed = TryParseDouble(spec.value);
        return !parsed || value.number != parsed.Value();
    }
    case FieldKind::Array:
        return !value.elements.IsEmpty();
    }

    return false;
}

uint64 ProjectSettingsSource::FieldKey(StringView name) const noexcept {
    for (int32 pass = 0; pass < 2; ++pass) {
        for (usize s = 0; s < SectionTotal; ++s) {
            if (pass == 0 && section_ >= 0 && s != static_cast<usize>(section_)) {
                continue;
            }

            for (usize f = 0; f < Sections[s].fields.Size(); ++f) {
                if (Sections[s].fields[f].name == name) {
                    return FieldKeyOf(s, f);
                }
            }
        }
    }

    return 0;
}

StringView ProjectSettingsSource::FieldText(StringView name) const noexcept {
    KeyParts parts;
    if (!Decode(FieldKey(name), parts) || !parts.field ||
        Sections[parts.section].fields[*parts.field].kind != FieldKind::Text) {
        return {};
    }

    return values_[GlobalField(parts.section, *parts.field)].text.View();
}

uint32 ProjectSettingsSource::RootCount() const noexcept {
    if (section_ < 0) {
        return static_cast<uint32>(SectionTotal);
    }

    return ChildCount(SectionKey(static_cast<usize>(section_)));
}

uint64 ProjectSettingsSource::RootKey(uint32 index) const noexcept {
    if (section_ < 0) {
        return SectionKey(index);
    }

    return ChildKey(SectionKey(static_cast<usize>(section_)), index);
}

uint32 ProjectSettingsSource::ChildCount(uint64 parent) const noexcept {
    KeyParts parts;
    if (!Decode(parent, parts) || parts.element) {
        return 0;
    }

    if (parts.group) {
        return static_cast<uint32>(groups_[*parts.group].children.Size());
    }

    if (parts.field) {
        return static_cast<uint32>(
            values_[GlobalField(parts.section, *parts.field)].elements.Size());
    }

    // 섹션의 바깥 묶음 수다.
    const usize end =
        parts.section + 1 < SectionTotal ? sectionGroupStart_[parts.section + 1] : groups_.Size();
    uint32 count = 0;
    for (usize g = sectionGroupStart_[parts.section]; g < end; ++g) {
        count += groups_[g].parent < 0 ? 1u : 0u;
    }

    return count;
}

uint64 ProjectSettingsSource::ChildKey(uint64 parent, uint32 index) const noexcept {
    KeyParts parts;
    if (!Decode(parent, parts) || parts.element) {
        return 0;
    }

    if (parts.group) {
        const Array<uint64>& children = groups_[*parts.group].children;
        return index < children.Size() ? children[index] : 0;
    }

    if (parts.field) {
        // 범위 밖 원소 번호는 키 비트를 넘어 다른 항목이 된다 — 0이다.
        const usize count = values_[GlobalField(parts.section, *parts.field)].elements.Size();
        return index < count ? ElementKey(parts.section, *parts.field, index) : 0;
    }

    const usize start = sectionGroupStart_[parts.section];
    const usize end =
        parts.section + 1 < SectionTotal ? sectionGroupStart_[parts.section + 1] : groups_.Size();
    uint32 seen = 0;
    for (usize g = start; g < end; ++g) {
        if (groups_[g].parent >= 0) {
            continue;
        }

        if (seen++ == index) {
            return GroupKey(parts.section, g - start);
        }
    }

    return 0;
}

bool ProjectSettingsSource::Describe(uint64 key, PropertyGridItem& out) const noexcept {
    KeyParts parts;
    if (!Decode(key, parts)) {
        return false;
    }

    out = {};
    out.key = key;
    if (parts.group) {
        const GroupInfo& group = groups_[*parts.group];
        // 섹션 하나를 볼 때 바깥 묶음은 범주(UE 설정 범주), 안 묶음·모든 설정의 묶음은 Group이다.
        out.kind = section_ >= 0 && group.parent < 0 ? PropertyGridItemKind::Category
                                                     : PropertyGridItemKind::Group;
        out.persistId = group.name;
        out.displayName = group.nameText.Clone();
        return true;
    }

    if (!parts.field) {
        out.kind = PropertyGridItemKind::Category;
        out.persistId = sectionTitles_[parts.section].View();
        out.displayName = sectionTitleTexts_[parts.section].Clone();
        return true;
    }

    const FieldSpec& spec = Sections[parts.section].fields[*parts.field];
    const FieldValue& value = values_[GlobalField(parts.section, *parts.field)];
    if (parts.element) {
        out.kind = PropertyGridItemKind::ArrayElement;
        out.persistId = spec.name;
        out.displayName = value.nameText.Clone();
        out.arrayIndex = static_cast<uint32>(*parts.element);
        out.valueText = value.elements[*parts.element].View();
        out.valueWidth = PropertyGridTextValueWidth;
        return true;
    }

    out.persistId = spec.name;
    out.displayName = value.nameText.Clone();
    out.differsFromDefault = Differs(parts.section, *parts.field);
    // 분할 화면을 끄면 배치 행이 비활성이다(UE EditCondition = bUseSplitscreen — 다른 속성이라
    // 체크 상자는 없다).
    out.enabled = !IsSplitLayout(spec.name) || SplitscreenOn();
    switch (spec.kind) {
    case FieldKind::Array:
        out.kind = PropertyGridItemKind::ArrayHeader;
        out.arrayCount = static_cast<uint32>(value.elements.Size());
        break;
    case FieldKind::Text:
        out.valueText = value.text.View();
        out.valueWidth = PropertyGridTextValueWidth;
        break;
    case FieldKind::Check:
        out.valueText = value.check ? "True" : "False";
        out.valueWidth = PropertyGridBoolValueWidth;
        break;
    case FieldKind::Choice:
        out.valueText = spec.choices[static_cast<usize>(value.choice)];
        // 지도 고르기는 자산 고르기 폭이다(UE SPropertyEditorAsset — 35.16절).
        out.valueWidth =
            spec.group == MapGroup ? PropertyGridAssetValueWidth : PropertyGridComboValueWidth;
        break;
    case FieldKind::Number:
    case FieldKind::SignedInteger:
    case FieldKind::PositiveInteger:
        // 숫자도 값 글자로 찾는다(UE 값 글자 검색).
        out.valueText = value.display.View();
        out.valueWidth = PropertyGridNumericValueWidth;
        break;
    }

    return true;
}

void ProjectSettingsSource::ValueChanged() noexcept {
    if (grid_) {
        WarnSource(grid_->UpdateItemStates(), "update the setting rows");
    }
}

void ProjectSettingsSource::StructureChanged() noexcept {
    if (grid_) {
        WarnSource(grid_->Refresh(), "refresh the settings");
    }
}

Result<SharedPtr<Element>> ProjectSettingsSource::MakeTextValue(uint64 key,
                                                                Allocator& allocator) noexcept {
    String* value = TextFor(key);
    if (!value) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::NotFound);
    }

    auto box = SharedPtr<EditableTextBox>::TryMake(allocator, allocator, shaper_, platform_, false);
    if (!box) {
        return Result<SharedPtr<Element>>::Failure(box.Error());
    }

    if (auto made = box.Value()->Initialize(value->View(), SettingsFontSize); !made) {
        return Result<SharedPtr<Element>>::Failure(made.Error());
    }

    // 글자는 바뀔 때마다 자료에 둔다(확정 전에 섹션을 바꿔도 남는다). 콜백은 키로 다시 찾는다 —
    // 행이 늦게 풀리는 사이 배열 저장소가 바뀌어도 옛 자리에 쓰지 않는다.
    ProjectSettingsSource* self = this;
    box.Value()->Editor().SetOnTextChanged(
        Delegate<void(StringView)>::CreateLambda([self, key](StringView text) noexcept {
            String* target = self->TextFor(key);
            if (!target) {
                Log::Warning(LogSettingsSource, "The setting {Key} is gone; the text is dropped",
                             key);
                return;
            }

            if (auto assigned = target->TryAssign(text); !assigned) {
                WarnSource(assigned, "store a text value");
                return;
            }

            self->ValueChanged();
        }));
    return Result<SharedPtr<Element>>::Success(box.Value());
}

ProjectSettingsSource::FieldValue* ProjectSettingsSource::ValueFor(uint64 key) noexcept {
    KeyParts parts;
    if (!Decode(key, parts) || !parts.field || parts.element) {
        return nullptr;
    }

    return &values_[GlobalField(parts.section, *parts.field)];
}

String* ProjectSettingsSource::TextFor(uint64 key) noexcept {
    KeyParts parts;
    if (!Decode(key, parts) || !parts.field) {
        return nullptr;
    }

    FieldValue& value = values_[GlobalField(parts.section, *parts.field)];
    if (parts.element) {
        return &value.elements[*parts.element];
    }

    return Sections[parts.section].fields[*parts.field].kind == FieldKind::Text ? &value.text
                                                                                : nullptr;
}

Result<void> ProjectSettingsSource::UpdateDisplay(usize section, usize field) noexcept {
    const FieldSpec& spec = Sections[section].fields[field];
    FieldValue& value = values_[GlobalField(section, field)];
    StringBuilder<> text(allocator_);
    auto written = Result<void>::Success();
    if (spec.kind == FieldKind::Number) {
        written = text.TryAppendFormat("{}", value.number);
    } else if (spec.kind == FieldKind::SignedInteger || spec.kind == FieldKind::PositiveInteger) {
        written = text.TryAppendFormat("{}", static_cast<int64>(value.number));
    }

    if (!written) {
        return written;
    }

    return value.display.TryAssign(text.View());
}

Result<SharedPtr<Element>> ProjectSettingsSource::MakeFieldValue(usize section, usize field,
                                                                 Allocator& allocator) noexcept {
    const FieldSpec& spec = Sections[section].fields[field];
    const FieldValue& value = values_[GlobalField(section, field)];
    const uint64 key = FieldKeyOf(section, field);
    ProjectSettingsSource* self = this;
    // 값 콜백은 포인터 대신 키를 잡고 부를 때 다시 찾는다(행이 늦게 풀려도 안전).
    const auto edit = [self, key](auto apply) noexcept {
        FieldValue* target = self->ValueFor(key);
        if (!target) {
            Log::Warning(LogSettingsSource, "The setting {Key} is gone; the edit is dropped", key);
            return;
        }

        apply(*target);
        self->ValueChanged();
    };
    switch (spec.kind) {
    case FieldKind::Text:
        return MakeTextValue(key, allocator);
    case FieldKind::Check: {
        auto check = SharedPtr<CheckBox>::TryMake(allocator, allocator);
        if (!check) {
            return Result<SharedPtr<Element>>::Failure(check.Error());
        }

        if (auto state =
                check.Value()->SetState(value.check ? CheckState::Checked : CheckState::Unchecked);
            !state) {
            return Result<SharedPtr<Element>>::Failure(state.Error());
        }

        check.Value()->SetOnChanged(
            Delegate<void(CheckState)>::CreateLambda([edit](CheckState state) noexcept {
                edit([state](FieldValue& target) noexcept {
                    target.check = state == CheckState::Checked;
                });
            }));
        return Result<SharedPtr<Element>>::Success(check.Value());
    }
    case FieldKind::Choice: {
        auto combo = SharedPtr<TextComboBox>::TryMake(allocator, allocator, shaper_);
        if (!combo) {
            return Result<SharedPtr<Element>>::Failure(combo.Error());
        }

        auto made = combo.Value()->Initialize(
            {.options = spec.choices,
             .selected = value.choice,
             .fontSize = SettingsFontSize,
             .onSelectionChanged = TextComboBox::SelectionHandler::CreateLambda(
                 [edit](int32 index, StringView, SelectionCause) noexcept {
                     if (index >= 0) {
                         edit([index](FieldValue& target) noexcept { target.choice = index; });
                     }
                 })});
        if (!made) {
            return Result<SharedPtr<Element>>::Failure(made.Error());
        }

        if (spec.group != MapGroup) {
            return Result<SharedPtr<Element>>::Success(combo.Value());
        }

        // 지도 선택은 레벨 썸네일 + 콤보다(UE 자산 선택기).
        auto row = SharedPtr<HorizontalStack>::TryMake(allocator, allocator);
        auto thumbnail = SharedPtr<Frame>::TryMake(allocator, allocator);
        if (!row || !thumbnail) {
            return Result<SharedPtr<Element>>::Failure(ErrorCode::OutOfMemory);
        }

        thumbnail.Value()->SetDesiredSize(MapThumbnailSize);
        thumbnail.Value()->SetVisibility(Visibility::HitTestInvisible);
        auto built = thumbnail.Value()->SetStyleBrush(
            StyleBrush::Svg(MapThumbnail, MapThumbnailSize, ThemeSlot::Foreground));
        if (built) {
            built = row.Value()->TryAddSlot(
                thumbnail.Value(), {.after = MapThumbnailGap, .alignment = StackAlignment::Center});
        }

        if (built) {
            built = row.Value()->TryAddSlot(
                combo.Value(), {.rule = StackSizeRule::Fill, .alignment = StackAlignment::Center});
        }

        return built ? Result<SharedPtr<Element>>::Success(row.Value())
                     : Result<SharedPtr<Element>>::Failure(built.Error());
    }
    case FieldKind::Number:
    case FieldKind::SignedInteger:
    case FieldKind::PositiveInteger: {
        auto spin = SharedPtr<SpinBox>::TryMake(allocator, allocator, shaper_, platform_);
        if (!spin) {
            return Result<SharedPtr<Element>>::Failure(spin.Error());
        }

        auto made = spin.Value()->Initialize(SettingsFontSize);
        if (made && spec.kind == FieldKind::SignedInteger) {
            made = spin.Value()->SetNumericKind(NumericKind::Int32);
        } else if (made && spec.kind == FieldKind::PositiveInteger) {
            made = spin.Value()->SetNumericKind(NumericKind::UInt32);
            if (made) {
                made = spin.Value()->SetValueRange(1.0, {});
            }
        } else if (made) {
            made = spin.Value()->SetValueRange(0.0, {});
        }

        if (made) {
            made = spin.Value()->SetValue(value.number);
        }

        if (!made) {
            return Result<SharedPtr<Element>>::Failure(made.Error());
        }

        spin.Value()->SetOnChanged(Delegate<void(double)>::CreateLambda(
            [self, key, section, field](double changed) noexcept {
                FieldValue* target = self->ValueFor(key);
                if (!target) {
                    Log::Warning(LogSettingsSource,
                                 "The setting {Key} is gone; the edit is dropped", key);
                    return;
                }

                target->number = changed;
                WarnSource(self->UpdateDisplay(section, field), "show a number");
                self->ValueChanged();
            }));
        return Result<SharedPtr<Element>>::Success(spin.Value());
    }
    case FieldKind::Array:
        // 배열 머리 값 칸은 격자가 만든다(원소 수·더하기·비우기).
        return Result<SharedPtr<Element>>::Success(SharedPtr<Element>{});
    }

    return Result<SharedPtr<Element>>::Failure(ErrorCode::InvalidArgument);
}

Result<SharedPtr<Element>> ProjectSettingsSource::MakeValueElement(const PropertyGridItem& item,
                                                                   Allocator& allocator) noexcept {
    KeyParts parts;
    if (!Decode(item.key, parts) || !parts.field) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::NotFound);
    }

    if (parts.element) {
        return MakeTextValue(item.key, allocator);
    }

    return MakeFieldValue(parts.section, *parts.field, allocator);
}

Result<void> ProjectSettingsSource::ResetField(usize section, usize field) noexcept {
    const FieldSpec& spec = Sections[section].fields[field];
    FieldValue& value = values_[GlobalField(section, field)];
    value.check = spec.value == "True";
    value.choice = ChoiceIndex(spec, spec.value);
    value.elements.Clear();
    if (spec.kind == FieldKind::Number || spec.kind == FieldKind::SignedInteger ||
        spec.kind == FieldKind::PositiveInteger) {
        // 처음 값은 Initialize가 숫자인지 확인했다.
        const auto parsed = TryParseDouble(spec.value);
        if (!parsed) {
            return Result<void>::Failure(parsed.Error());
        }

        value.number = parsed.Value();
    }

    if (auto shown = UpdateDisplay(section, field); !shown) {
        return shown;
    }

    return value.text.TryAssign(spec.value);
}

void ProjectSettingsSource::OnResetToDefault(uint64 key) noexcept {
    KeyParts parts;
    if (!Decode(key, parts) || !parts.field || parts.element) {
        return;
    }

    WarnSource(ResetField(parts.section, *parts.field), "reset a setting");
    // 값 칸이 옛 값을 보이므로 다시 만든다(행은 다음 배치에서 다시 묶인다).
    StructureChanged();
}

Array<String>* ProjectSettingsSource::ElementArray(uint64 key, usize& index) noexcept {
    KeyParts parts;
    if (!Decode(key, parts) || !parts.field ||
        Sections[parts.section].fields[*parts.field].kind != FieldKind::Array) {
        return nullptr;
    }

    index = parts.element ? *parts.element : 0;
    return &values_[GlobalField(parts.section, *parts.field)].elements;
}

void ProjectSettingsSource::OnArrayAdd(uint64 key) noexcept {
    usize index = 0;
    Array<String>* elements = ElementArray(key, index);
    if (!elements) {
        return;
    }

    if (elements->Size() >= MaxArrayElements) {
        Log::Warning(LogSettingsSource, "Project Settings arrays hold at most {Count} elements",
                     MaxArrayElements);
        return;
    }

    String element(allocator_);
    auto added = element.TryAssign(NewArrayElement);
    if (added) {
        added = elements->TryPushBack(Move(element));
    }

    WarnSource(added, "add an array element");
}

void ProjectSettingsSource::OnArrayClear(uint64 key) noexcept {
    usize index = 0;
    if (Array<String>* elements = ElementArray(key, index)) {
        elements->Clear();
    }
}

void ProjectSettingsSource::OnArrayInsert(uint64 key) noexcept {
    usize index = 0;
    Array<String>* elements = ElementArray(key, index);
    if (!elements) {
        return;
    }

    if (elements->Size() >= MaxArrayElements) {
        Log::Warning(LogSettingsSource, "Project Settings arrays hold at most {Count} elements",
                     MaxArrayElements);
        return;
    }

    String element(allocator_);
    auto inserted = element.TryAssign(NewArrayElement);
    if (inserted) {
        inserted = elements->TryInsert(Move(element), index);
    }

    WarnSource(inserted, "insert an array element");
}

void ProjectSettingsSource::OnArrayDelete(uint64 key) noexcept {
    usize index = 0;
    Array<String>* elements = ElementArray(key, index);
    if (elements && index < elements->Size()) {
        WarnSource(elements->TryRemoveAt(index), "delete an array element");
    }
}

void ProjectSettingsSource::OnArrayDuplicate(uint64 key) noexcept {
    usize index = 0;
    Array<String>* elements = ElementArray(key, index);
    if (!elements || index >= elements->Size() || elements->Size() >= MaxArrayElements) {
        return;
    }

    String element(allocator_);
    auto duplicated = element.TryAssign((*elements)[index].View());
    if (duplicated) {
        duplicated = elements->TryInsert(Move(element), index + 1);
    }

    WarnSource(duplicated, "duplicate an array element");
}

bool ProjectSettingsSource::CanArrayDuplicate(uint64 key) const noexcept {
    KeyParts parts;
    if (!Decode(key, parts) || !parts.field || !parts.element) {
        return false;
    }

    return values_[GlobalField(parts.section, *parts.field)].elements.Size() < MaxArrayElements;
}

bool ProjectSettingsSource::CanArrayInsert(uint64 key) const noexcept {
    return CanArrayDuplicate(key);
}

bool ProjectSettingsSource::CopyText(uint64 key, String& out) const noexcept {
    KeyParts parts;
    if (!Decode(key, parts) || !parts.field) {
        return false;
    }

    const FieldSpec& spec = Sections[parts.section].fields[*parts.field];
    const FieldValue& value = values_[GlobalField(parts.section, *parts.field)];
    if (parts.element) {
        return static_cast<bool>(out.TryAssign(value.elements[*parts.element].View()));
    }

    switch (spec.kind) {
    case FieldKind::Text:
        return static_cast<bool>(out.TryAssign(value.text.View()));
    case FieldKind::Check:
        return static_cast<bool>(out.TryAssign(value.check ? TrueText : FalseText));
    case FieldKind::Choice:
        return static_cast<bool>(out.TryAssign(spec.choices[static_cast<usize>(value.choice)]));
    case FieldKind::Number:
    case FieldKind::SignedInteger:
    case FieldKind::PositiveInteger:
        return static_cast<bool>(out.TryAssign(value.display.View()));
    case FieldKind::Array:
        break;
    }

    return false;
}

bool ProjectSettingsSource::CanCopy(uint64 key) const noexcept {
    String ignored(allocator_);
    return CopyText(key, ignored);
}

bool ProjectSettingsSource::CanPaste(uint64 key) const noexcept {
    return CanCopy(key);
}

void ProjectSettingsSource::OnCopy(uint64 key) noexcept {
    String text(allocator_);
    if (!CopyText(key, text)) {
        Log::Warning(LogSettingsSource, "The setting {Key} has no text to copy", key);
        return;
    }

    if (!platform_.writeClipboardText) {
        Log::Warning(LogSettingsSource, "The clipboard is not available to Project Settings");
        return;
    }

    WarnSource(platform_.writeClipboardText(text.View()), "copy a setting");
}

void ProjectSettingsSource::OnPaste(uint64 key) noexcept {
    String text(allocator_);
    if (!platform_.readClipboardText) {
        Log::Warning(LogSettingsSource, "The clipboard is not available to Project Settings");
        return;
    }

    if (auto read = platform_.readClipboardText(text); !read) {
        WarnSource(read, "read the clipboard");
        return;
    }

    KeyParts parts;
    if (!Decode(key, parts) || !parts.field) {
        return;
    }

    // 종류에 맞게 읽는다(맞지 않는 글자는 원인을 남기고 바꾸지 않는다).
    const FieldSpec& spec = Sections[parts.section].fields[*parts.field];
    FieldValue& value = values_[GlobalField(parts.section, *parts.field)];
    const StringView pasted = text.View();
    auto applied = Result<void>::Success();
    if (parts.element) {
        applied = value.elements[*parts.element].TryAssign(pasted);
    } else if (spec.kind == FieldKind::Text) {
        applied = value.text.TryAssign(pasted);
    } else if (spec.kind == FieldKind::Check && (pasted == TrueText || pasted == FalseText)) {
        value.check = pasted == TrueText;
    } else if (spec.kind == FieldKind::Choice) {
        bool found = false;
        for (usize i = 0; i < spec.choices.Size(); ++i) {
            if (spec.choices[i] == pasted) {
                value.choice = static_cast<int32>(i);
                found = true;
            }
        }

        applied =
            found ? Result<void>::Success() : Result<void>::Failure(ErrorCode::InvalidArgument);
    } else if (const auto number = TryParseDouble(pasted);
               number && (spec.kind == FieldKind::Number || spec.kind == FieldKind::SignedInteger ||
                          spec.kind == FieldKind::PositiveInteger)) {
        value.number = number.Value();
        applied = UpdateDisplay(parts.section, *parts.field);
    } else {
        applied = Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!applied) {
        Log::Warning(LogSettingsSource, "'{Text}' cannot be pasted into '{Name}': {Error}", pasted,
                     spec.name, ErrorCodeName(applied.Error()));
        return;
    }

    // 값 칸이 옛 값을 보이므로 다시 만든다.
    StructureChanged();
}

bool ProjectSettingsSource::InitialExpansion(const PropertyGridItem& item, bool advanced,
                                             bool defaultExpanded) const noexcept {
    if (!advanced && item.kind == PropertyGridItemKind::Group) {
        return true;
    }

    return defaultExpanded;
}

} // namespace rocks::ui::gallery
