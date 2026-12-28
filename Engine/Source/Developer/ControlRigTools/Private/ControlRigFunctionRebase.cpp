#include "ControlRigFunctionRebase.h"
#include "ControlRigCallTarget.h"
#include "ControlRigConversion.h"

#include <ControlRig/RigNodeRegistry.h>
#include <ControlRigTools/ControlRigCallFunctionProperties.generated.h>
#include <ControlRigTools/ControlRigCatalog.h>
#include <ControlRigTools/ControlRigNodeKeys.h>
#include <ControlRigTools/ControlRigVariableLink.generated.h>
#include <ControlRigTools/ControlRigVariableProperties.generated.h>
#include <Core/Move.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/GraphNameOrder.h>
#include <NodeGraph/NodePropertyList.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>

namespace rocks {

namespace {

using Problem = ControlRigConversionProblem;
using Rewritten = Result<ControlRigConversionProblem>;

bool IsSameName(StringView left, StringView right) noexcept {
    return nodegraph::CompareNameText(left, right) == 0;
}

} // namespace

Result<void> ControlRigFunctionRebase::ReadLinks(Span<const uint8> call,
                                                 Array<Link>& out) const noexcept {
    auto properties = OpenRigNodeProperties(
        GeneratedType<ControlRigCallFunctionProperties>::Schema(), call, out.GetAllocator());
    if (!properties) {
        return Result<void>::Failure(properties.Error());
    }

    auto list = properties.Value().OpenStructArray("variables",
                                                   GeneratedType<ControlRigVariableLink>::Schema());
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    for (usize index = 0; index < list.Value().Count(); ++index) {
        auto link = list.Value().Element(index);
        auto inner =
            link ? link.Value().ReadText("inner") : Result<StringView>::Failure(link.Error());
        auto outer =
            inner ? link.Value().ReadText("outer") : Result<StringView>::Failure(inner.Error());
        if (!outer) {
            return Result<void>::Failure(outer.Error());
        }

        if (auto added = out.TryPushBack(Link{inner.Value(), outer.Value()}); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> ControlRigFunctionRebase::ReadLinks(Span<const uint8> call) noexcept {
    links_.Clear();
    return asset_ != Guid{} ? ReadLinks(call, links_) : Result<void>::Success();
}

Result<void> ControlRigFunctionRebase::AddMoved(Guid from, Guid to, StringView name) noexcept {
    MovedFunction moved{from, to, String(moved_.GetAllocator())};
    auto named = moved.name.TryAssign(name);
    return named ? moved_.TryPushBack(Move(moved)) : Move(named);
}

const ControlRigFunctionRebase::MovedFunction*
ControlRigFunctionRebase::FindMoved(Guid from) const noexcept {
    for (const MovedFunction& moved : moved_) {
        if (moved.from == from) {
            return &moved;
        }
    }

    return nullptr;
}

Guid ControlRigFunctionRebase::MovedTo(Guid from) const noexcept {
    const MovedFunction* const moved = FindMoved(from);
    return moved != nullptr ? moved->to : Guid{};
}

const ControlRigFunctionRebase::Link*
ControlRigFunctionRebase::Find(StringView inner) const noexcept {
    // 겹치면 앞의 것이다. 컴파일도 그렇다.
    for (const Link& link : links_) {
        if (IsSameName(link.inner, inner) && !link.outer.IsEmpty()) {
            return &link;
        }
    }

    return nullptr;
}

bool ControlRigFunctionRebase::HasSameLinks(const ControlRigFunctionRebase& other) const noexcept {
    const auto covers = [](const ControlRigFunctionRebase& left,
                           const ControlRigFunctionRebase& right) noexcept {
        for (const Link& link : left.links_) {
            const Link* const mine = left.Find(link.inner);
            const Link* const theirs = right.Find(link.inner);
            if ((mine != nullptr) != (theirs != nullptr) ||
                (mine != nullptr && !IsSameName(mine->outer, theirs->outer))) {
                return false;
            }
        }

        return true;
    };
    return covers(*this, other) && covers(other, *this);
}

Result<Array<Array<uint8>>>
ControlRigFunctionRebase::LinkRecords(Span<const Link> links) const noexcept {
    using Written = Result<Array<Array<uint8>>>;
    Allocator& allocator = links_.GetAllocator();
    Array<Array<uint8>> records(allocator);
    for (const Link& link : links) {
        nodegraph::NodePropertyWriter writer(allocator,
                                             GeneratedType<ControlRigVariableLink>::Schema());
        auto inner = writer.WriteText("inner", link.inner);
        auto outer = writer.WriteText("outer", link.outer);
        if (!inner || !outer) {
            return Written::Failure(!inner ? inner.Error() : outer.Error());
        }

        auto record = writer.Finish();
        if (!record) {
            return Written::Failure(record.Error());
        }

        if (auto added = records.TryPushBack(Move(record.Value())); !added) {
            return Written::Failure(added.Error());
        }
    }

    return Written::Success(Move(records));
}

Rewritten ControlRigFunctionRebase::RewriteVariable(const nodegraph::GraphNode& node,
                                                    Array<uint8>& out) const noexcept {
    Allocator& allocator = out.GetAllocator();
    auto use = ControlRigVariableUse::Read(catalog_, node, allocator);
    if (!use) {
        return Rewritten::Failure(use.Error());
    }

    // 이름이 없는 노드는 컴파일이 진단한다.
    if (use.Value().isLocal || use.Value().name.IsEmpty()) {
        return Rewritten::Success(Problem::None);
    }

    const Link* const link = Find(use.Value().name);
    if (link == nullptr) {
        return Rewritten::Success(Problem::VariableNotLinked);
    }

    const TypeSchema& schema = GeneratedType<ControlRigVariableProperties>::Schema();
    auto properties = OpenRigNodeProperties(schema, node.properties.bytes.View(), allocator);
    if (!properties) {
        return Rewritten::Failure(properties.Error());
    }

    nodegraph::NodePropertyWriter writer(allocator, schema);
    constexpr StringView Taken[] = {"name"};
    if (auto copied = writer.CopyFieldsExcept(properties.Value(), Taken); !copied) {
        return Rewritten::Failure(copied.Error());
    }

    if (auto written = writer.WriteText("name", link->outer); !written) {
        return Rewritten::Failure(written.Error());
    }

    auto bytes = writer.Finish();
    if (!bytes) {
        return Rewritten::Failure(bytes.Error());
    }

    out = Move(bytes.Value());
    return Rewritten::Success(Problem::None);
}

Rewritten ControlRigFunctionRebase::RewriteCall(const nodegraph::GraphNode& node,
                                                Array<uint8>& out) const noexcept {
    Allocator& allocator = out.GetAllocator();
    const Span<const uint8> bytes = node.properties.bytes.View();
    auto target = ControlRigCallTarget::Read(bytes, allocator);
    if (!target) {
        return Rewritten::Failure(target.Error());
    }

    // 가리키는 함수가 없는 노드는 컴파일이 진단한다.
    if (target.Value().function == Guid{}) {
        return Rewritten::Success(Problem::None);
    }

    const bool isSibling = target.Value().rig == Guid{} || target.Value().rig == asset_;
    if (isSibling && FindMoved(target.Value().function) != nullptr) {
        auto written = Retarget(bytes, target.Value().function, out);
        return written ? Rewritten::Success(Problem::None) : Rewritten::Failure(written.Error());
    }

    Guid rig = isSibling ? asset_ : target.Value().rig;
    Array<Link> links(allocator);
    if (isSibling) {
        // 같은 rig 안의 부르기는 이음을 물려받았다. 이제 에셋이 바뀌므로 적는다.
        if (auto copied = links.TryAppend(links_.View()); !copied) {
            return Rewritten::Failure(copied.Error());
        }
    } else if (auto read = ReadLinks(bytes, links); !read) {
        return Rewritten::Failure(read.Error());
    }

    for (Link& link : links) {
        // 물려받은 이음은 이미 이쪽 변수를 가리킨다. 비어 있는 것은 잇지 않은 채 둔 것이다.
        if (isSibling || link.outer.IsEmpty()) {
            continue;
        }

        const Link* const outer = Find(link.outer);
        if (outer == nullptr) {
            // 셋째 rig의 함수가 더는 쓰지 않는 옛 이음일 수 있다. 비워 두면 쓰는 것만 컴파일이
            // 알린다. 이 rig의 함수면 이음을 적을 곳이 없다.
            if (rig == self_) {
                return Rewritten::Success(Problem::VariableNotLinked);
            }

            link.outer = StringView();
            continue;
        }

        link.outer = outer->outer;
        if (rig == self_ && !IsSameName(link.inner, link.outer)) {
            return Rewritten::Success(Problem::VariableLinkedOtherwise);
        }
    }

    // 이 문서의 함수를 부르는 노드에는 rig와 이음이 없다.
    if (rig == self_) {
        rig = Guid{};
        links.Clear();
    }

    auto written = WriteCall(bytes, Target{rig, target.Value().function, links.View(), {}}, out);
    return written ? Rewritten::Success(Problem::None) : Rewritten::Failure(written.Error());
}

Result<void> ControlRigFunctionRebase::Retarget(Span<const uint8> call, Guid from,
                                                Array<uint8>& out) const noexcept {
    const MovedFunction* const moved = FindMoved(from);
    return moved != nullptr
               ? WriteCall(call, Target{Guid{}, moved->to, {}, moved->name.View()}, out)
               : Result<void>::Failure(ErrorCode::NotFound);
}

Result<void> ControlRigFunctionRebase::WriteCall(Span<const uint8> call, const Target& target,
                                                 Array<uint8>& out) const noexcept {
    Allocator& allocator = out.GetAllocator();
    const TypeSchema& schema = GeneratedType<ControlRigCallFunctionProperties>::Schema();
    auto properties = OpenRigNodeProperties(schema, call, allocator);
    auto records = LinkRecords(target.links);
    auto name = properties ? properties.Value().ReadText("name")
                           : Result<StringView>::Failure(properties.Error());
    if (!name || !records) {
        return Result<void>::Failure(!name ? name.Error() : records.Error());
    }

    nodegraph::NodePropertyWriter writer(allocator, schema);
    constexpr StringView Taken[] = {"rig", "function", "name", "variables"};
    if (auto copied = writer.CopyFieldsExcept(properties.Value(), Taken); !copied) {
        return copied;
    }

    if (auto written = writer.WriteGuid("rig", target.rig); !written) {
        return written;
    }

    if (auto written = writer.WriteGuid("function", target.function); !written) {
        return written;
    }

    const StringView title = target.name.IsEmpty() ? name.Value() : target.name;
    if (auto written = writer.WriteText("name", title); !written) {
        return written;
    }

    if (auto written = writer.WriteRecordArray(
            "variables", GeneratedType<ControlRigVariableLink>::Schema(), records.Value().View());
        !written) {
        return written;
    }

    auto written = writer.Finish();
    if (!written) {
        return Result<void>::Failure(written.Error());
    }

    out = Move(written.Value());
    return Result<void>::Success();
}

Rewritten ControlRigFunctionRebase::Rewrite(const nodegraph::GraphNode& node,
                                            Array<uint8>& out) const noexcept {
    out.Clear();
    if (asset_ == Guid{}) {
        return Rewritten::Success(Problem::None);
    }

    return node.type == catalog_.FindName(ControlRigCallFunctionNodeKey)
               ? RewriteCall(node, out)
               : RewriteVariable(node, out);
}

} // namespace rocks
