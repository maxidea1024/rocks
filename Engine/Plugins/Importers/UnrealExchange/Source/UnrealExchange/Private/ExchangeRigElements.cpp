#include "ExchangeRigElements.h"

#include "ExchangeRigConnectors.h"
#include "ExchangeRigControl.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>

namespace rocks::exchange_detail {

namespace exchange_rig_elements {

using Row = ExchangeControlRigRow;

constexpr StringView ReferenceName = "Reference";
constexpr StringView PhysicsName = "Physics";
constexpr StringView TagsName = "Tags";
constexpr StringView DisplayNameKey = "DisplayName";
constexpr StringView ArraySuffix = "Array";
// ControlRigElement::parents의 상한이다.
constexpr usize MaxParents = 255;

struct MetadataLeaf {
    StringView name;
    ExchangeRigLeaf leaf;
};

// UE ERigMetadataType이다. 배열이면 뒤에 Array가 붙는다.
constexpr MetadataLeaf MetadataLeaves[] = {
    {"Bool", ExchangeRigLeaf::Bool},         {"Float", ExchangeRigLeaf::Float},
    {"Int32", ExchangeRigLeaf::Int},         {"Name", ExchangeRigLeaf::Name},
    {"Vector", ExchangeRigLeaf::Vec3},       {"Rotator", ExchangeRigLeaf::Rotator},
    {"Quat", ExchangeRigLeaf::Quaternion},   {"Transform", ExchangeRigLeaf::Transform},
    {"LinearColor", ExchangeRigLeaf::Color}, {"RigElementKey", ExchangeRigLeaf::Element},
};

bool FindMetadataLeaf(StringView type, ExchangeRigCell& cell) noexcept {
    cell.isArray = type.EndsWith(ArraySuffix, StringComparison::CaseSensitive);
    const StringView name =
        cell.isArray ? type.SliceBytes(0, type.ByteCount() - ArraySuffix.ByteCount()) : type;
    for (const MetadataLeaf& known : MetadataLeaves) {
        if (known.name == name) {
            cell.leaf = known.leaf;
            return true;
        }
    }

    return false;
}

} // namespace exchange_rig_elements

Result<void> ExchangeRigElements::Read(JsonValue items) noexcept {
    if (auto collected = Collect(items); !collected) {
        return collected;
    }

    if (auto named = NameSources(); !named) {
        return named;
    }

    for (const Source& source : sources_) {
        if (!source.isElement) {
            continue;
        }

        if (auto read = ReadElement(source); !read) {
            return read;
        }
    }

    if (previewElements_ != 0) {
        Log::Info(LogUnrealExchangeControlRig,
                  "Unreal Control Rig {Asset}: {Count} elements are only a preview of the module "
                  "and are not imported",
                  context_.asset, previewElements_);
    }

    if (moduleElements_ != 0) {
        Log::Info(LogUnrealExchangeControlRig,
                  "Unreal Control Rig {Asset}: {Count} elements belong to modules and are not "
                  "imported; the modules make them again",
                  context_.asset, moduleElements_);
    }

    if (editorControls_ != 0) {
        Log::Info(LogUnrealExchangeControlRig,
                  "Unreal Control Rig {Asset}: {Count} controls have settings that only the Unreal "
                  "editor uses, such as driven controls or space choices; they are not imported",
                  context_.asset, editorControls_);
    }

    return type_ == ExchangeControlRigType::RigModule ? ReadConnectors() : Result<void>::Success();
}

bool ExchangeRigElements::ReadKey(JsonValue item, StringView& text, RigElementKind& kind) noexcept {
    StringView type;
    if (!ReadString(Member(item, "type"), type) || !ReadString(Member(item, "name"), text)) {
        return false;
    }

    if (type == exchange_rig_elements::ReferenceName) {
        kind = Reference;
        return true;
    }

    if (type == exchange_rig_elements::PhysicsName) {
        kind = Physics;
        return true;
    }

    return FindExchangeRigKind(type, kind);
}

Result<void> ExchangeRigElements::Collect(JsonValue items) noexcept {
    using exchange_rig_elements::Row;
    return context_.ForEach(items, Row::Elements, "data.elements",
                            [&](JsonValue item, usize index) noexcept -> Result<void> {
                                Source source;
                                source.json = item;
                                if (!ReadKey(item, source.text, source.key.kind)) {
                                    return context_.CorruptRow(Row::Elements, "data.elements");
                                }

                                const auto name = context_.names.TryIntern(source.text);
                                if (!name && name.Error() == ErrorCode::OutOfMemory) {
                                    return Result<void>::Failure(name.Error());
                                }

                                if (!name || name.Value().IsNone()) {
                                    return context_.CorruptRow(Row::Elements, "data.elements");
                                }

                                source.key.name = name.Value();
                                const auto inserted =
                                    indices_.Insert(source.key, static_cast<uint32>(index));
                                if (!inserted) {
                                    return Result<void>::Failure(inserted.Error());
                                }

                                if (inserted.Value() != InsertOutcome::Inserted) {
                                    return context_.CorruptRow(Row::Elements, source.text);
                                }

                                if (auto placed = Place(source); !placed) {
                                    return placed;
                                }

                                return sources_.TryPushBack(source);
                            });
}

Result<void> ExchangeRigElements::Place(Source& source) noexcept {
    using exchange_rig_elements::Row;
    const RigElementKind kind = source.key.kind;
    const bool isModule = type_ == ExchangeControlRigType::RigModule;
    if (kind == RigElementKind::Connector) {
        source.isParent = isModule;
        return isModule ? Result<void>::Success()
                        : context_.WarnItem(Row::Elements, source.text,
                                            "only a rig module has connectors; it is not imported");
    }

    // 뺀 요소를 따르던 것의 자리를 셈할 때도 쓴다.
    const bool isControl = kind == RigElementKind::Control;
    const bool isExact = ExchangeRigContext::ReadTransform(
        Member(source.json, isControl ? StringView("offset") : StringView("local")), source.local);
    if (kind == Reference || kind == Physics) {
        return context_.WarnItem(Row::Elements, source.text,
                                 kind == Reference
                                     ? StringView("Rocks has no reference elements; the elements "
                                                  "under it follow its parent")
                                     : StringView("Rocks has no physics elements; the elements "
                                                  "under it follow its parent"));
    }

    bool isImported = false;
    if (!OptBool(Member(source.json, "imported"), isImported)) {
        return context_.CorruptRow(Row::Elements, source.text);
    }

    // UE는 모듈을 끼울 때 커넥터만 넣는다. 적힌 요소는 미리 보기다.
    if (isModule && !isImported) {
        ++previewElements_;
        return Result<void>::Success();
    }

    // 조립 rig에 이름공간이 있는 요소는 모듈이 만든 것이다.
    if (type_ == ExchangeControlRigType::ModularRig && ExchangeRigNames::NeedsChange(source.text)) {
        ++moduleElements_;
        return Result<void>::Success();
    }

    source.isElement = true;
    source.isParent = kind != RigElementKind::Curve;
    return isExact ? Result<void>::Success()
                   : context_.WarnItem(Row::Elements, source.text,
                                       "its transform cannot be used; the identity is used");
}

Result<void> ExchangeRigElements::NameSources() noexcept {
    // 바꿀 것이 없는 이름을 먼저 정한다. 바꾼 이름이 그것과 겹치면 바꾼 쪽에 번호가 붙는다.
    for (const bool isChanged : {false, true}) {
        for (Source& source : sources_) {
            const bool isNamed = source.isElement || source.key.kind == RigElementKind::Connector;
            if (!isNamed || ExchangeRigNames::NeedsChange(source.text) != isChanged) {
                continue;
            }

            const auto name = names_.Add(source.key, source.text);
            if (!name) {
                return Result<void>::Failure(name.Error());
            }

            source.name = name.Value();
            if (isChanged) {
                Log::Info(LogUnrealExchangeControlRig,
                          "Unreal Control Rig {Asset}: the element {Item} is renamed; Rocks keeps "
                          "\"/\" for module names",
                          context_.asset, source.text);
            }
        }
    }

    return Result<void>::Success();
}

Result<void> ExchangeRigElements::ReadElement(const Source& source) noexcept {
    ControlRigElement element(context_.allocator);
    element.kind = source.key.kind;
    element.name = source.name;
    if (element.kind == RigElementKind::Bone) {
        (void)ReadBool(Member(source.json, "imported"), element.isFromSkeleton);
    }

    if (element.kind == RigElementKind::Curve) {
        double value = 0.0;
        if (!OptNumber(Member(source.json, "value"), value)) {
            return context_.CorruptRow(exchange_rig_elements::Row::Elements, source.text);
        }

        if (value != 0.0) {
            if (auto warned = context_.WarnItem(exchange_rig_elements::Row::Elements, source.text,
                                                "the curves of a Rocks rig start at 0; its initial "
                                                "value is not imported");
                !warned) {
                return warned;
            }
        }
    }

    if (auto read = ReadParents(source, element); !read) {
        return read;
    }

    if (auto read = ReadMetadata(source, element); !read) {
        return read;
    }

    if (element.kind == RigElementKind::Control) {
        if (auto read = ReadControl(source, element); !read) {
            return read;
        }
    }

    return out_.elements.TryPushBack(Move(element));
}

Result<void> ExchangeRigElements::ReadParents(const Source& source,
                                              ControlRigElement& out) noexcept {
    using exchange_rig_elements::Row;
    if (out.kind == RigElementKind::Curve) {
        return Result<void>::Success();
    }

    out.transform = source.local;
    JsonValue parents = Member(source.json, "parents");
    // 부모가 모두 빠졌으면 그 부모의 부모로 올라간다. 요소의 수만큼이면 뿌리에 닿는다.
    for (usize step = 0; step <= sources_.Size(); ++step) {
        const Source* dropped = nullptr;
        const auto add = [&](JsonValue item, usize) noexcept -> Result<void> {
            StringView text;
            RigElementKey key;
            if (!ReadKey(item, text, key.kind)) {
                return context_.CorruptRow(Row::Elements, source.text);
            }

            const auto name = context_.names.TryIntern(text);
            const uint32* const index =
                name ? indices_.Find(RigElementKey{key.kind, name.Value()}) : nullptr;
            if (index == nullptr) {
                return !name && name.Error() == ErrorCode::OutOfMemory
                           ? Result<void>::Failure(name.Error())
                           : context_.WarnItem(Row::Elements, source.text,
                                               "one of its parents is not in the rig");
            }

            const Source& parent = sources_[*index];
            if (!parent.isParent) {
                dropped = dropped == nullptr ? &parent : dropped;
                return Result<void>::Success();
            }

            return AddParent(source, parent, Member(item, "weight"), out);
        };
        if (auto done = context_.ForEach(parents, Row::Elements, source.text, add); !done) {
            return done;
        }

        if (!out.parents.IsEmpty() || dropped == nullptr) {
            return Result<void>::Success();
        }

        out.transform = Transform3d::MultiplyDiscardShear(out.transform, dropped->local);
        parents = Member(dropped->json, "parents");
    }

    return context_.CorruptRow(Row::Elements, source.text);
}

Result<void> ExchangeRigElements::AddParent(const Source& source, const Source& parent,
                                            JsonValue weight, ControlRigElement& out) noexcept {
    using exchange_rig_elements::Row;
    const usize limit = HasRigParentWeights(out.kind) ? exchange_rig_elements::MaxParents : 1;
    if (out.parents.Size() >= limit) {
        return context_.WarnItem(Row::Elements, source.text,
                                 "it has more parents than Rocks allows; the later ones are not "
                                 "imported");
    }

    ControlRigParent added;
    added.kind = parent.key.kind;
    added.name = parent.name;
    if (!OptNumber(Member(weight, "Location"), added.weight.x) ||
        !OptNumber(Member(weight, "Rotation"), added.weight.y) ||
        !OptNumber(Member(weight, "Scale"), added.weight.z)) {
        return context_.CorruptRow(Row::Elements, source.text);
    }

    if (!added.weight.IsFinite()) {
        added.weight = Vec3d::One();
        if (auto warned = context_.WarnItem(Row::Elements, source.text,
                                            "a parent weight is not a number; 1 is used");
            !warned) {
            return warned;
        }
    }

    return out.parents.TryPushBack(added);
}

Result<void> ExchangeRigElements::ReadMetadata(const Source& source,
                                               ControlRigElement& out) noexcept {
    return context_.ForEach(Member(source.json, "metadata"), exchange_rig_elements::Row::Elements,
                            source.text, [&](JsonValue item, usize) noexcept -> Result<void> {
                                return ReadMetadataItem(source, item, out);
                            });
}

Result<void> ExchangeRigElements::ReadMetadataItem(const Source& source, JsonValue item,
                                                   ControlRigElement& out) noexcept {
    using namespace exchange_rig_elements;
    StringView text;
    StringView type;
    ExchangeRigCell cell(context_.allocator);
    if (!ReadString(Member(item, "name"), text) || !ReadString(Member(item, "type"), type)) {
        return context_.CorruptRow(Row::Elements, source.text);
    }

    const auto name = context_.names.TryIntern(text);
    if (!name && name.Error() == ErrorCode::OutOfMemory) {
        return Result<void>::Failure(name.Error());
    }

    if (!name || name.Value().IsNone() || !FindMetadataLeaf(type, cell)) {
        return context_.WarnItem(Row::Elements, source.text,
                                 "one of its metadata has a type or name Rocks cannot use and is "
                                 "not imported");
    }

    ControlRigMetadata metadata(context_.allocator);
    const auto isExact = values_.Read(Member(item, "value"), cell, metadata.value);
    if (!isExact) {
        return Result<void>::Failure(isExact.Error());
    }

    if (!isExact.Value()) {
        if (auto warned = context_.WarnItem(Row::Elements, source.text,
                                            "a metadata value cannot be kept as it is; the nearest "
                                            "or default value is used");
            !warned) {
            return warned;
        }
    }

    if (NameTextEquals(text, TagsName) && cell.isArray && cell.leaf == ExchangeRigLeaf::Name) {
        for (const Name tag : metadata.value.names) {
            if (tag.IsNone() || out.tags.Contains(tag)) {
                continue;
            }

            if (auto added = out.tags.TryPushBack(tag); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    metadata.name = name.Value();
    metadata.type = ExchangeRigValueType(cell.leaf);
    metadata.isArray = cell.isArray;
    return out.metadata.TryPushBack(Move(metadata));
}

Result<void> ExchangeRigElements::ReadControl(const Source& source,
                                              ControlRigElement& out) noexcept {
    ExchangeRigControl read(context_.allocator);
    if (auto done = ReadExchangeRigControl(context_, source.json, source.text, read); !done) {
        return done;
    }

    editorControls_ += read.hasEditorSettings ? 1 : 0;
    read.control.name = source.name;
    if (auto added = out_.controls.TryPushBack(Move(read.control)); !added) {
        return added;
    }

    if (read.displayName.IsNone() || read.displayName == source.key.name) {
        return Result<void>::Success();
    }

    const auto key = context_.names.TryIntern(exchange_rig_elements::DisplayNameKey);
    if (!key) {
        return Result<void>::Failure(key.Error());
    }

    // 사용자가 같은 이름으로 단 메타데이터가 있으면 그것을 지킨다.
    for (const ControlRigMetadata& metadata : out.metadata) {
        if (metadata.name == key.Value()) {
            return Result<void>::Success();
        }
    }

    ControlRigMetadata metadata(context_.allocator);
    metadata.name = key.Value();
    metadata.type = RigValueType::Name;
    if (auto added = metadata.value.names.TryPushBack(read.displayName); !added) {
        return added;
    }

    return out.metadata.TryPushBack(Move(metadata));
}

Result<void> ExchangeRigElements::ReadConnectors() noexcept {
    ExchangeRigConnectors connectors(context_, out_.connectors);
    for (const Source& source : sources_) {
        if (source.key.kind != RigElementKind::Connector) {
            continue;
        }

        if (auto read = connectors.Read(source.json, source.text, source.name); !read) {
            return read;
        }
    }

    return connectors.Finish("RigModule");
}

} // namespace rocks::exchange_detail
