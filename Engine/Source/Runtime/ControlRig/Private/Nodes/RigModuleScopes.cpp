#include "RigModuleScopes.h"

#include "RigPropertyFields.h"

#include <ControlRig/RigPoseItem.h>

namespace rocks::rig_nodes {

namespace {

constexpr RigNodePin ModulePin = RigInputPin("Module", RigValueType::Name);

Result<void> ReadFields(nodegraph::NodePropertyReader& properties,
                        RigMetadataScopeProperties& out) noexcept {
    return RigPropertyFields(properties).Enum("scope", RigMetadataScope::Rig, out.scope).Finish();
}

uint32 RootOf(const RigHierarchy& hierarchy, uint32 module) noexcept {
    while (hierarchy.ParentModule(module) != RigHierarchy::NoModule) {
        module = hierarchy.ParentModule(module);
    }

    return module;
}

} // namespace

Result<void> ReadItemScope(RigSettingsReader& reader, RigItemScopeProperties& out) noexcept {
    return RigPropertyFields(reader.Properties()).Bool("isWholeRig", out.isWholeRig).Finish();
}

Result<void> ReadMetadataScope(RigSettingsReader& reader,
                               RigMetadataScopeProperties& out) noexcept {
    return ReadFields(reader.Properties(), out);
}

Result<void> AddModulePin(nodegraph::NodePropertyReader& properties,
                          RigNodePinList& pins) noexcept {
    RigMetadataScopeProperties settings;
    if (auto read = ReadFields(properties, settings);
        !read || settings.scope != RigMetadataScope::Named) {
        return read;
    }

    return pins.Add(ModulePin);
}

bool ReadMetadataModule(RigNodeContext& context, const RigMetadataScopeProperties& scope,
                        Inputs inputs, uint32& out) noexcept {
    constexpr uint32 None = RigHierarchy::NoModule;
    const RigHierarchy& hierarchy = context.Hierarchy();
    out = context.Module();
    if (out == None) {
        return true;
    }

    switch (scope.scope) {
    case RigMetadataScope::Module:
        break;
    case RigMetadataScope::Parent:
        out = hierarchy.ParentModule(out) != None ? hierarchy.ParentModule(out) : out;
        break;
    case RigMetadataScope::Root:
        out = RootOf(hierarchy, out);
        break;
    case RigMetadataScope::Named:
        out = hierarchy.FindModule(inputs.Last().Get<Name>());
        if (out == None) {
            context.Fail(RigNodeError::InvalidValue);
            return false;
        }

        break;
    case RigMetadataScope::Rig:
        out = None;
        break;
    }

    return true;
}

Result<void> ReadModuleLevel(RigSettingsReader& reader, RigModuleLevelProperties& out) noexcept {
    return RigPropertyFields(reader.Properties())
        .Enum("module", RigModuleLevel::Root, out.module)
        .Finish();
}

bool FindModuleAt(const RigNodeContext& context, RigModuleLevel level, uint32& out) noexcept {
    const RigHierarchy& hierarchy = context.Hierarchy();
    out = context.Module();
    if (level == RigModuleLevel::Parent) {
        out = out != RigHierarchy::NoModule ? hierarchy.ParentModule(out) : out;
        return out != RigHierarchy::NoModule;
    }

    if (level == RigModuleLevel::Root && out != RigHierarchy::NoModule) {
        out = RootOf(hierarchy, out);
    }

    return true;
}

void ResolveElements(const RigNodeContext& context, RigValueType type, void* values,
                     uint32 count) noexcept {
    if (!context.NeedsResolve()) {
        return;
    }

    if (type == RigValueType::Element) {
        for (RigElementRef& item :
             Span<RigElementRef>(static_cast<RigElementRef*>(values), count)) {
            item = context.Resolve(item);
        }
    } else if (type == RigValueType::PoseItem) {
        for (RigPoseItem& item : Span<RigPoseItem>(static_cast<RigPoseItem*>(values), count)) {
            item.element = context.Resolve(item.element);
        }
    }
}

} // namespace rocks::rig_nodes
