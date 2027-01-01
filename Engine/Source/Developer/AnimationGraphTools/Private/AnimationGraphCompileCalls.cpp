#include "AnimationGraphCompilation.h"

#include "AnimationValueRecord.h"

#include <AnimationGraph/AnimationPathName.h>
#include <AnimationGraph/AnimationProgramLimits.h>
#include <AnimationGraphTools/AnimationGraphSignature.h>

// 입력 pose와 그래프 부르기를 확인한다(Docs/Design/AnimationGraph 19.2·19.3절).
namespace rocks {

namespace {

const AnimationCallValue* FindSignatureParameter(const AnimationGraphSignature& signature,
                                                 Name name) noexcept {
    for (const AnimationCallValue& parameter : signature.parameters) {
        if (parameter.name == name) {
            return &parameter;
        }
    }

    return nullptr;
}

} // namespace

Result<void> AnimationGraphCompilation::CheckPathName(uint32 index, Name pin, StringView name,
                                                      bool& isValid) noexcept {
    if (!HasAnimationPathSeparator(name)) {
        return Result<void>::Success();
    }

    isValid = false;
    return ReportFormat(Code::InvalidPathName, index, pin, "The name '{}' cannot contain '{}'",
                        name, AnimationPathSeparator);
}

// 결과에 이어지지 않은 것도 부르는 쪽이 보는 서명에 든다. 그래서 문서의 입력 pose를 모두 본다.
Result<void> AnimationGraphCompilation::AddInputPose(uint32 index) noexcept {
    if (auto opened = Open(index); !opened) {
        return opened;
    }

    const Node& node = nodes_[index];
    if (node.type == nullptr) {
        return Result<void>::Success();
    }

    auto text = ReadAnimationNodeName(*node.graph, *node.type, allocator_);
    if (!text) {
        return ReportUnless(text.Error(), Code::InvalidProperties, index, Name(),
                            "The name of the input pose cannot be read");
    }

    auto name = names_.TryIntern(text.Value());
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    if (name.Value().IsNone()) {
        return Report(Code::EmptyName, index, Name(), "The input pose has no name");
    }

    bool isValid = true;
    if (auto checked = CheckPathName(index, Name(), text.Value(), isValid); !checked || !isValid) {
        return checked;
    }

    if (parameters_.Find(name.Value()) != nullptr) {
        return ReportFormat(Code::DuplicateInputPose, index, Name(),
                            "A parameter is also named '{}'. Both become pins of the node that "
                            "calls this graph",
                            text.Value());
    }

    auto added = inputPoses_.FindOrAdd(name.Value(), uint32(index));
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    const uint32 first = *added.Value().value;
    return first == index ? Result<void>::Success()
                          : ReportSameName(Code::DuplicateInputPose, first, index,
                                           "Another input pose is also named '{}'", text.Value());
}

Result<void> AnimationGraphCompilation::CheckCallName(uint32 index, bool& isValid) noexcept {
    isValid = false;
    const Node& node = nodes_[index];
    auto text = ReadAnimationNodeName(*node.graph, *node.type, allocator_);
    if (!text) {
        return ReportUnless(text.Error(), Code::InvalidProperties, index, Name(),
                            "The name of the node cannot be read");
    }

    auto name = names_.TryIntern(text.Value());
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    if (name.Value().IsNone()) {
        return Report(Code::EmptyName, index, Name(), "The node has no name");
    }

    isValid = true;
    if (auto checked = CheckPathName(index, Name(), text.Value(), isValid); !checked || !isValid) {
        return checked;
    }

    if (NameTextEquals(text.Value(), AnimationPostProcessPathName)) {
        isValid = false;
        return ReportFormat(Code::InvalidPathName, index, Name(),
                            "The name '{}' is reserved for the post process graph", text.Value());
    }

    auto added = calls_.FindOrAdd(name.Value(), uint32(index));
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    const uint32 first = *added.Value().value;
    return first == index
               ? Result<void>::Success()
               : ReportSameName(Code::DuplicateCall, first, index,
                                "Another node that calls a graph is also named '{}'", text.Value());
}

// 노드의 핀과 불린 그래프의 서명을 견준다. 핀의 이름이 입력 pose와 파라미터의 이름이다.
Result<void> AnimationGraphCompilation::CheckCallPins(uint32 index) noexcept {
    const AnimationGraphSignature* signature = input_.assets[nodes_[index].asset].signature;
    if (signature == nullptr) {
        // 부르는 쪽이 불린 그래프의 서명을 주지 않았다.
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const Name input : signature->inputs) {
        bool found = false;
        for (const Pin& pin : PinsOf(index)) {
            found = found || (pin.type.input && pin.type.type == AnimationPinType::Pose &&
                              pin.name == input);
        }

        if (found) {
            continue;
        }

        if (auto reported = Report(Code::CallMissingInput, index, input,
                                   "The called graph has an input pose that the node does not "
                                   "have. Update the pins of the node");
            !reported) {
            return reported;
        }
    }

    for (const Pin& pin : PinsOf(index)) {
        if (!pin.type.input) {
            continue;
        }

        const bool isPose = pin.type.type == AnimationPinType::Pose;
        const AnimationCallValue* parameter =
            isPose ? nullptr : FindSignatureParameter(*signature, pin.name);
        if (isPose ? !signature->inputs.Contains(pin.name) : parameter == nullptr) {
            if (auto reported =
                    Report(Code::CallUnknownPin, index, pin.name,
                           isPose ? StringView("The called graph has no such input pose. Update "
                                               "the pins of the node")
                                  : StringView("The called graph has no such parameter. Update "
                                               "the pins of the node"));
                !reported) {
                return reported;
            }

            continue;
        }

        if (isPose || ToAnimationPinType(parameter->type) == pin.type.type) {
            continue;
        }

        if (auto reported = Report(Code::CallTypeMismatch, index, pin.name,
                                   "The parameter of the called graph has another type. Update "
                                   "the pins of the node");
            !reported) {
            return reported;
        }
    }

    return Result<void>::Success();
}

// 에셋 자체의 문제다. index가 None이면 결과에 이어진 노드가 쓰지 않는 에셋이다.
Result<void> AnimationGraphCompilation::CheckAsset(uint32 index, uint32 asset) noexcept {
    const AnimationGraphAssetInfo& info = input_.assets[asset];
    const Guid id = info.reference.asset;
    const bool isGraph = info.reference.kind == AnimationReferenceKind::Graph;
    const StringView where =
        index == None ? StringView(" in the asset list of the graph") : StringView();
    assetChecks_[asset] = true;
    if (info.reference.kind != AnimationReferenceKind::Curve && !info.sameSkeleton) {
        if (auto reported = ReportFormat(
                isGraph ? Code::CallSkeletonMismatch : Code::SkeletonMismatch, index, Name(),
                "The asset {}{} uses another skeleton than the graph", id, where);
            !reported) {
            return reported;
        }
    }

    if (!isGraph || info.signature == nullptr) {
        return Result<void>::Success();
    }

    if (info.signature->recursive) {
        return ReportFormat(Code::RecursiveGraph, index, Name(),
                            "The graph {}{} calls itself or this graph again", id, where);
    }

    return info.signature->callDepth + 1 <= AnimationMaxCallDepth
               ? Result<void>::Success()
               : ReportFormat(Code::CallTooDeep, index, Name(),
                              "The graph {}{} calls other graphs too deeply. The limit is {} "
                              "graphs inside each other",
                              id, where, AnimationMaxCallDepth);
}

// 배열에 있는 에셋은 이어진 노드가 쓰지 않아도 재생 자료를 읽을 때 함께 읽힌다.
Result<void> AnimationGraphCompilation::CheckUnusedAssets() noexcept {
    for (uint32 asset = 0; asset < input_.assets.Size(); ++asset) {
        if (assetChecks_[asset]) {
            continue;
        }

        if (auto checked = CheckAsset(None, asset); !checked) {
            return checked;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationGraphCompilation::CheckCallCount() noexcept {
    usize units = 1;
    for (const uint32 index : reached_) {
        if (KindOf(index) == AnimationNodeKind::CallGraph && nodes_[index].asset != None) {
            const AnimationGraphSignature* signature = input_.assets[nodes_[index].asset].signature;
            units += signature != nullptr ? signature->unitCount : 1;
        }
    }

    return units <= AnimationMaxGraphUnits
               ? Result<void>::Success()
               : ReportFormat(Code::TooManyCalls, None, Name(),
                              "The graph and the graphs it calls make more than {} graphs",
                              AnimationMaxGraphUnits);
}

} // namespace rocks
