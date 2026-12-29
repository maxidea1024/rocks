#include "ControlRigModuleRigReader.h"

#include "ControlRigLog.h"

#include <Base/Compiler.h>
#include <ControlRig/ControlRig.h>
#include <ControlRig/ControlRigHierarchy.h>
#include <ControlRig/RigProgramFile.h>
#include <Core/Containers/HashMap.h>
#include <Core/Assert.h>
#include <Core/Move.h>

namespace rocks {
namespace control_rig_module_rig_reader {

Result<void> CopyValue(const ControlRigValue& source, ControlRigValue& target) noexcept {
    auto copied = target.numbers.TryAppend(source.numbers.View());
    return copied ? target.names.TryAppend(source.names.View()) : Move(copied);
}

Result<void> AddElement(const ControlRigElement& source, ControlRigModuleRig& out) noexcept {
    Allocator& allocator = out.elements.GetAllocator();
    ControlRigElement element(allocator);
    element.kind = source.kind;
    element.name = source.name;
    element.transform = source.transform;
    if (auto copied = element.parents.TryAppend(source.parents.View()); !copied) {
        return copied;
    }

    if (auto copied = element.tags.TryAppend(source.tags.View()); !copied) {
        return copied;
    }

    for (const ControlRigMetadata& metadata : source.metadata) {
        ControlRigMetadata added(allocator);
        added.name = metadata.name;
        added.type = metadata.type;
        added.isArray = metadata.isArray;
        if (auto copied = CopyValue(metadata.value, added.value); !copied) {
            return copied;
        }

        if (auto pushed = element.metadata.TryPushBack(Move(added)); !pushed) {
            return pushed;
        }
    }

    return out.elements.TryPushBack(Move(element));
}

Result<void> AddControl(const ControlRigControl& source, ControlRigModuleRig& out) noexcept {
    ControlRigControl control(out.controls.GetAllocator());
    control.name = source.name;
    control.type = source.type;
    control.role = source.role;
    control.primaryAxis = source.primaryAxis;
    control.rotationOrder = source.rotationOrder;
    control.isShapeVisible = source.isShapeVisible;
    control.shapeColor = source.shapeColor;
    control.shapeName = source.shapeName;
    control.shapeTransform = source.shapeTransform;
    if (auto copied = control.limits.TryAppend(source.limits.View()); !copied) {
        return copied;
    }

    if (auto copied = control.value.TryAppend(source.value.View()); !copied) {
        return copied;
    }

    return out.controls.TryPushBack(Move(control));
}

Result<void> ReadContents(const ControlRig& rig, ControlRigModuleRig& out) noexcept {
    for (const ControlRigConnector& connector : rig.connectors) {
        const ControlRigModuleRig::Connector added{
            connector.name, connector.isOptional, connector.isArray, connector.isAfterConstruction};
        if (auto pushed = out.connectors.TryPushBack(added); !pushed) {
            return pushed;
        }
    }

    // 스켈레톤의 본과 커브는 이 rig를 혼자 볼 때 쓰는 것이다.
    for (const ControlRigElement& element : rig.elements) {
        if (element.isFromSkeleton) {
            continue;
        }

        if (auto added = AddElement(element, out); !added) {
            return added;
        }
    }

    for (const ControlRigControl& control : rig.controls) {
        if (auto added = AddControl(control, out); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 선택 커넥터마다 딸린 요소를 찾는다. 요소의 부모는 앞에서 검사했다.
class DependentFinder {
public:
    explicit DependentFinder(ControlRigModuleRig& rig) noexcept
        : rig_(rig), links_(rig.elements.GetAllocator()), firstLinks_(rig.elements.GetAllocator()),
          visits_(rig.elements.GetAllocator()), open_(rig.elements.GetAllocator()) {
    }

    Result<void> Find() noexcept {
        if (auto linked = LinkParents(); !linked) {
            return linked;
        }

        for (uint32 connector = 0; connector < rig_.connectors.Size(); ++connector) {
            if (!rig_.connectors[connector].isOptional) {
                continue;
            }

            if (auto added = AddFollowers(connector); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

private:
    static constexpr uint32 NoIndex = ControlRigModuleRig::NoIndex;

    // 부모 하나를 적은 요소의 목록이다.
    struct Link {
        uint32 element = 0;
        uint32 next = NoIndex;
    };

    // 요소가 앞이고 커넥터가 그 뒤인 번호다.
    uint32 ConnectorNode(uint32 connector) const noexcept {
        return static_cast<uint32>(rig_.elements.Size()) + connector;
    }

    Result<void> LinkParents() noexcept {
        const uint32 count = ConnectorNode(static_cast<uint32>(rig_.connectors.Size()));
        if (auto resized = firstLinks_.TryResize(count); !resized) {
            return resized;
        }

        if (auto resized = visits_.TryResize(rig_.elements.Size()); !resized) {
            return resized;
        }

        for (uint32& link : firstLinks_) {
            link = NoIndex;
        }

        HashMap<RigElementKey, uint32> places(rig_.elements.GetAllocator());
        for (uint32 element = 0; element < rig_.elements.Size(); ++element) {
            visits_[element] = NoIndex;
            const RigElementKey key{rig_.elements[element].kind, rig_.elements[element].name};
            if (auto inserted = places.Insert(key, element); !inserted) {
                return Result<void>::Failure(inserted.Error());
            }
        }

        for (uint32 element = 0; element < rig_.elements.Size(); ++element) {
            for (const ControlRigParent& parent : rig_.elements[element].parents) {
                const bool isConnector = parent.kind == RigElementKind::Connector;
                const uint32* const place =
                    isConnector ? nullptr : places.Find(RigElementKey{parent.kind, parent.name});
                ROCKS_ASSERT(isConnector || place != nullptr);
                const uint32 node =
                    isConnector ? ConnectorNode(rig_.FindConnector(parent.name)) : *place;
                const Link link{element, firstLinks_[node]};
                if (auto pushed = links_.TryPushBack(link); !pushed) {
                    return pushed;
                }

                firstLinks_[node] = static_cast<uint32>(links_.Size()) - 1;
            }
        }

        return Result<void>::Success();
    }

    Result<void> AddFollowers(uint32 connector) noexcept {
        open_.Clear();
        uint32 node = ConnectorNode(connector);
        for (;;) {
            for (uint32 link = firstLinks_[node]; link != NoIndex; link = links_[link].next) {
                const uint32 element = links_[link].element;
                if (visits_[element] == connector) {
                    continue;
                }

                visits_[element] = connector;
                const ControlRigModuleRig::Dependent dependent{connector, element};
                if (auto pushed = rig_.dependents.TryPushBack(dependent); !pushed) {
                    return pushed;
                }

                if (auto pushed = open_.TryPushBack(uint32(element)); !pushed) {
                    return pushed;
                }
            }

            if (open_.IsEmpty()) {
                return Result<void>::Success();
            }

            node = open_[open_.Size() - 1];
            (void)open_.TryPopBack();
        }
    }

    ControlRigModuleRig& rig_;
    Array<Link> links_;
    Array<uint32> firstLinks_;
    // 요소마다 마지막으로 거친 커넥터다.
    Array<uint32> visits_;
    Array<uint32> open_;
};

Result<void> ReadProgram(const ControlRig& rig, const RigNodeRegistry& nodes, NamePool& names,
                         ControlRigModuleRig& out) noexcept {
    if (rig.program.IsEmpty()) {
        Log::Error(LogControlRig, "Control rig {Asset} is not compiled", rig.Id());
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto program = LoadRigProgram(rig.program.View(), nodes, names, out.variables.GetAllocator());
    if (!program) {
        Log::Error(LogControlRig, "The program of control rig {Asset} cannot be loaded ({Error})",
                   rig.Id(), ErrorCodeName(program.Error()));
        return Result<void>::Failure(program.Error());
    }

    out.program = Move(program.Value());
    for (const RigProgram::Variable& variable : out.program->Variables()) {
        const ControlRigModuleRig::Variable added{variable.name, variable.type, variable.isArray,
                                                  variable.isPublic, Name()};
        if (auto pushed = out.variables.TryPushBack(added); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> ReadVariables(const ControlRig& rig, ControlRigModuleRig& out) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    for (const ControlRigVariable& variable : rig.variables) {
        const ControlRigModuleRig::Variable added{variable.name, variable.type, variable.isArray,
                                                  variable.isPublic, variable.enumType};
        if (auto pushed = out.variables.TryPushBack(added); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
#else
    (void)rig;
    (void)out;
    return Result<void>::Failure(ErrorCode::Unsupported);
#endif
}

Result<void> Read(const ControlRig& rig, const RigNodeRegistry* nodes, NamePool& names,
                  ControlRigModuleRig& out) noexcept {
    out.asset = rig.Id();
    {
        RigHierarchy hierarchy(out.elements.GetAllocator());
        if (auto built = BuildRigHierarchy(rig, hierarchy); !built) {
            return built;
        }
    }

    if (auto read = ReadContents(rig, out); !read) {
        return read;
    }

    if (auto found = DependentFinder(out).Find(); !found) {
        return found;
    }

    return nodes != nullptr ? ReadProgram(rig, *nodes, names, out) : ReadVariables(rig, out);
}

} // namespace control_rig_module_rig_reader

Result<SharedPtr<const ControlRigModuleRig>>
ReadControlRigModuleRig(const ControlRig& rig, const RigNodeRegistry* nodes, NamePool& names,
                        Allocator& allocator) noexcept {
    using Made = Result<SharedPtr<const ControlRigModuleRig>>;
    auto made = SharedPtr<ControlRigModuleRig>::TryMake(allocator, allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    auto read = control_rig_module_rig_reader::Read(rig, nodes, names, *made.Value());
    if (!read) {
        return Made::Failure(read.Error() == ErrorCode::OutOfMemory ? ErrorCode::OutOfMemory
                                                                    : ErrorCode::InvalidArgument);
    }

    return Made::Success(SharedPtr<const ControlRigModuleRig>(Move(made.Value())));
}

uint32 ControlRigModuleRig::FindVariable(Name name) const noexcept {
    for (uint32 index = 0; index < variables.Size(); ++index) {
        if (variables[index].name == name) {
            return index;
        }
    }

    return NoIndex;
}

uint32 ControlRigModuleRig::FindConnector(Name name) const noexcept {
    for (uint32 index = 0; index < connectors.Size(); ++index) {
        if (connectors[index].name == name) {
            return index;
        }
    }

    return NoIndex;
}

} // namespace rocks
