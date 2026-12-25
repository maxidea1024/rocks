#include "MaterialNodeKeys.h"

#include "EditorMaterialLog.h"

#include <Base/Guid.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <EditorMaterial/MaterialEditorIds.h>
#include <Input/InputTypes.h>
#include <Localization/Loc.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral MaterialNodeCommandCategory =
    Loc("MaterialEditor.NodeKeys.Category", "Material Editor - Spawn Nodes");
constexpr TextLiteral MaterialNodeCommandToolTip =
    Loc("MaterialEditor.NodeKeys.ToolTip",
        "Hold down the bound keys and left click in the graph panel to spawn a {Node} node.");

// 명령 하나다. 이름은 노드 메뉴의 이름과 같다(등록 서술의 영어 원문).
struct MaterialNodeKeyRow {
    // 명령 번호다(단축키 파일이 가리킨다 — 바꾸거나 다시 쓰지 않는다).
    uint64 id = 0;
    StringView type;
    StringView name;
    input::Key key = input::Key::None;
    bool shift = false;
};

// UE BaseEditorPerProjectUserSettings.ini의 [MaterialEditorSpawnNodes]와 같다.
constexpr MaterialNodeKeyRow MaterialNodeKeyRows[] = {
    {1, "Material.Add", "Add", input::Key::A},
    {2, "Material.BumpOffset", "BumpOffset", input::Key::B},
    {3, "Material.Divide", "Divide", input::Key::D},
    {4, "Material.Power", "Power", input::Key::E},
    {5, "Material.FunctionCall", "Function Call", input::Key::F},
    {6, "Material.If", "If", input::Key::I},
    {7, "Material.LinearInterpolate", "Lerp", input::Key::L},
    {8, "Material.Multiply", "Multiply", input::Key::M},
    {9, "Material.Normalize", "Normalize", input::Key::N},
    {10, "Material.OneMinus", "1-x", input::Key::O},
    {11, "Material.Panner", "Panner", input::Key::P},
    {12, "Material.ReflectionVector", "Reflection Vector", input::Key::R},
    {13, "Material.ScalarParameter", "Scalar Parameter", input::Key::S},
    {14, "Material.TextureSample", "Texture Sample", input::Key::T},
    {15, "Material.TextureCoordinate", "Texture Coordinate", input::Key::U},
    {16, "Material.VectorParameter", "Vector Parameter", input::Key::V},
    {17, "Material.Constant", "Constant", input::Key::Digit1},
    {18, "Material.Constant2", "Constant2", input::Key::Digit2},
    {19, "Material.Constant3", "Constant3", input::Key::Digit3},
    {20, "Material.Constant4", "Constant4", input::Key::Digit4},
    {21, nodegraph::RerouteNodeTypeName, "Reroute", input::Key::R, true},
};
constexpr usize MaterialNodeKeyCount = sizeof(MaterialNodeKeyRows) / sizeof(MaterialNodeKeyRow);

constexpr Guid MaterialNodeCommandId(const MaterialNodeKeyRow& row) noexcept {
    return Guid{MaterialNodeCommandDomain, row.id};
}

} // namespace

Result<void> DefineMaterialNodeCommands(ui::CommandSet& set) noexcept {
    for (const MaterialNodeKeyRow& row : MaterialNodeKeyRows) {
        const Guid id = MaterialNodeCommandId(row);
        if (set.Find(id) != nullptr) {
            continue;
        }

        const Text name = Text::FromValue(row.name);
        if (auto added = set.Add(id, name,
                                 Text::Format(MaterialNodeCommandToolTip, {{"Node", name.Clone()}}),
                                 {.primary = {.key = row.key, .shift = row.shift}, .secondary = {}},
                                 MaterialNodeCommandCategory);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

MaterialNodeKeys::MaterialNodeKeys(Allocator& allocator) noexcept : types_(allocator) {
}

MaterialNodeKeys::~MaterialNodeKeys() noexcept {
    Stop();
}

Result<void> MaterialNodeKeys::Start(const nodegraph::NodeTypeRegistry& registry,
                                     const SharedPtr<const ui::CommandSet>& set,
                                     ui::BindingManager& bindings,
                                     ChangedHandler&& changed) noexcept {
    if (bindings_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!set) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    types_.Clear();
    for (const MaterialNodeKeyRow& row : MaterialNodeKeyRows) {
        auto type = registry.Names().TryFind(row.type);
        if (!type) {
            Log::Error(LogEditorMaterial,
                       "The material node registry has no {Type} node type; its key cannot be used",
                       row.type);
            types_.Clear();
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (auto added = types_.TryPushBack(type.Value()); !added) {
            types_.Clear();
            return added;
        }
    }

    auto observed = bindings.AddOnChanged(Move(changed));
    if (!observed) {
        types_.Clear();
        return Result<void>::Failure(observed.Error());
    }

    set_ = set;
    bindings_ = &bindings;
    changed_ = observed.Value();
    return Result<void>::Success();
}

void MaterialNodeKeys::Stop() noexcept {
    if (bindings_ != nullptr) {
        bindings_->RemoveOnChanged(changed_);
        bindings_ = nullptr;
    }

    set_.Reset();
    types_.Clear();
}

Optional<nodegraph::GraphActionEntry>
MaterialNodeKeys::EntryOf(const ui::KeyChord& chord) const noexcept {
    if (bindings_ == nullptr) {
        return {};
    }

    const Optional<ui::CommandChordMatch> match = bindings_->FindByChord(chord, *set_);
    for (usize index = 0; match && index < MaterialNodeKeyCount; ++index) {
        const MaterialNodeKeyRow& row = MaterialNodeKeyRows[index];
        if (MaterialNodeCommandId(row) == match->command) {
            nodegraph::GraphActionEntry entry;
            entry.kind = nodegraph::GraphActionKind::NodeType;
            entry.displayName = row.name;
            entry.nodeType = types_[index];
            return entry;
        }
    }

    return {};
}

Text MaterialNodeKeys::TextOf(const nodegraph::GraphActionEntry& entry) const noexcept {
    if (bindings_ == nullptr || entry.kind != nodegraph::GraphActionKind::NodeType ||
        entry.hostItem != Guid{}) {
        return {};
    }

    for (usize index = 0; index < MaterialNodeKeyCount; ++index) {
        if (types_[index] != entry.nodeType) {
            continue;
        }

        const ui::CommandInfo* info = set_->Find(MaterialNodeCommandId(MaterialNodeKeyRows[index]));
        auto text = info != nullptr
                        ? ui::KeyChordText(ui::FirstValidChord(bindings_->Chords(*info)))
                        : Result<Text>::Success(Text());
        return text ? Move(text.Value()) : Text();
    }

    return {};
}

} // namespace rocks::editor
