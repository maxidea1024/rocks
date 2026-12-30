#pragma once

#include <ControlRigTools/Tests/ControlRigAssetTestScene.h>
#include <ControlRigTools/Tests/ControlRigModuleListContent.h>

#include <Base/InitializerList.h>
#include <ControlRig/ControlRigModuleRigs.h>
#include <ControlRigTools/ControlRigConnectorTargets.h>
#include <ControlRigTools/ControlRigModuleChange.h>
#include <ControlRigTools/ControlRigModuleCommands.h>
#include <ControlRigTools/ControlRigModuleEditContext.h>
#include <ControlRigTools/ControlRigNodeKeys.h>
#include <Core/Text/StringBuilder.h>

// 모듈을 고치는 명령의 시험이 함께 쓰는 장면이다(Docs/Design/ControlRig 18.13절).
namespace rocks::rig_tools_test {

inline constexpr uint64 LegPackageId = 0x9240;
inline constexpr uint64 ToePackageId = 0x9241;

// rig는 조립 rig다. 바탕에 본 root, thigh_l, calf_l, foot_l, thigh_r, calf_r, foot_r과 root의 소켓
// hip_l, hip_r, 커브 smile이 있다. 변수는 log, pace, focus(Element), pace_l, pace_r다.
//
// leg는 모듈 rig다. 기본 커넥터 base, 기본 커넥터의 자손인 본에 잇는 end, 선택 커넥터 pole이 있고
// base를 따르는 소켓 knee와 그것을 따르는 소켓 ankle을 넣는다. 공개 변수는 speed(Float),
// offset(Vec3, 기본값 (1, 2, 3)), goal(Element), frame(Transform)이다.
//
// toe는 모듈 rig다. 소켓에 잇는 기본 커넥터 base만 있다. 공개 변수는 speed(Float)다.
struct ModuleEditScene : AssetScene {
    using Kind = RigElementKind;
    using RuleKind = ControlRigConnectorRuleKind;

    ModuleEditScene() noexcept : result(env.allocator) {
        ready =
            ready && Create<ControlRig>(LegPackageId, leg) && Create<ControlRig>(ToePackageId, toe);
        if (!ready) {
            return;
        }

        AddElement(rig, Kind::Bone, "root");
        for (const StringView side : {StringView("_l"), StringView("_r")}) {
            AddSide("thigh", side, "root", StringView());
            AddSide("calf", side, "thigh", side);
            AddSide("foot", side, "calf", side);
        }

        AddElement(rig, Kind::Socket, "hip_l", Kind::Bone, "root");
        AddElement(rig, Kind::Socket, "hip_r", Kind::Bone, "root");
        AddElement(rig, Kind::Curve, "smile");

        AddConnector(leg, "base").isPrimary = true;
        AddConnector(leg, "end");
        AddRule(leg, RuleKind::ChildOfPrimary);
        AddRule(leg, RuleKind::Kind).elementKind = Kind::Bone;
        AddConnector(leg, "pole").isOptional = true;
        AddElement(leg, Kind::Socket, "knee", Kind::Connector, "base");
        AddElement(leg, Kind::Socket, "ankle", Kind::Socket, "knee");
        CompileScene legContent(env);
        AddPublic(legContent, "speed", RigValueType::Float);
        const double offset[] = {1.0, 2.0, 3.0};
        AddPublic(legContent, "offset", RigValueType::Vec3, offset);
        AddPublic(legContent, "goal", RigValueType::Element);
        AddPublic(legContent, "frame", RigValueType::Transform);
        PutInto(leg, legContent);

        AddConnector(toe, "base").isPrimary = true;
        AddRule(toe, RuleKind::Kind).elementKind = Kind::Socket;
        CompileScene toeContent(env);
        AddPublic(toeContent, "speed", RigValueType::Float);
        PutInto(toe, toeContent);

        CompileScene content(env);
        content.AddVariable("pace", RigValueType::Float);
        content.AddVariable("focus", RigValueType::Element);
        content.AddVariable("pace_l", RigValueType::Float);
        content.AddVariable("pace_r", RigValueType::Float);
        Put(content);
        Compile();
    }

    void Compile() noexcept {
        ready = ready && Compile(leg) && Compile(toe) && Compile(rig);
    }

    bool Compile(const TestPackage& target) noexcept {
        diagnostics.items.Clear();
        return UpdateControlRigProgram(Registry(), Registry().OwnerAccess(), target.object,
                                       env.documentNodes, env.allocator, diagnostics)
            .IsOk();
    }

    void AddPublic(CompileScene& content, StringView name, RigValueType type,
                   Span<const double> numbers = {}) noexcept {
        content.AddVariable(name, type, false, numbers);
        content.variables[content.variables.Size() - 1].isPublic = true;
    }

    void AddElement(const TestPackage& target, Kind kind, StringView name,
                    Kind parentKind = Kind::Bone, StringView parent = StringView()) noexcept {
        ControlRigElement element(env.allocator);
        element.kind = kind;
        element.name = env.N(name);
        if (!parent.IsEmpty()) {
            ControlRigParent followed;
            followed.kind = parentKind;
            followed.name = env.N(parent);
            CHECK(element.parents.TryPushBack(followed));
        }

        CHECK(RigOf(target).elements.TryPushBack(Move(element)));
    }

    ControlRigConnector& AddConnector(const TestPackage& target, StringView name) noexcept {
        ControlRigConnector connector(env.allocator);
        connector.name = env.N(name);
        CHECK(RigOf(target).connectors.TryPushBack(Move(connector)));
        return LastConnector(target);
    }

    ControlRigConnector& LastConnector(const TestPackage& target) noexcept {
        Array<ControlRigConnector>& connectors = RigOf(target).connectors;
        return connectors[connectors.Size() - 1];
    }

    // 마지막 커넥터에 규칙을 더한다.
    ControlRigConnectorRule& AddRule(const TestPackage& target, RuleKind kind,
                                     int32 parent = ControlRigConnectorRule::NoParent) noexcept {
        Array<ControlRigConnectorRule>& rules = LastConnector(target).rules;
        ControlRigConnectorRule rule;
        rule.kind = kind;
        rule.parent = parent;
        CHECK(rules.TryPushBack(rule));
        return rules[rules.Size() - 1];
    }

    ControlRigModuleEditContext Context() noexcept {
        return {Registry(), access, env.names, env.nodes, bones};
    }

    RigElementKey Key(Kind kind, StringView name) noexcept {
        return {kind, env.N(name)};
    }

    RigElementKey Bone(StringView name) noexcept {
        return Key(Kind::Bone, name);
    }

    RigElementKey Socket(StringView name) noexcept {
        return Key(Kind::Socket, name);
    }

    // 이 시험 환경에는 시험 노드만 있으므로 엔진의 노드를 쓸 때 더한다.
    bool UseEngineNode(StringView key) noexcept {
        const RegisteredRigNode* const node = EngineRigNodes().Find(key);
        return node != nullptr && env.nodes.Register(node->type, ModuleLease()).IsOk() &&
               env.documentNodes.Update().IsOk();
    }

    // target이 Construction에서 메시의 본을 들이는 모듈 rig가 되고, 명령은 본 tail과 그 자식 tip이
    // 있는 메시로 rig를 만든다.
    bool MakeImporter(const TestPackage& target) noexcept {
        if (!UseEngineNode("Rig.ImportBones")) {
            return false;
        }

        AddConnector(target, "base").isPrimary = true;
        CompileScene content(env);
        content.From(content.Add(ControlRigConstructionNodeKey), "Then");
        (void)content.Step("Rig.ImportBones");
        PutInto(target, content);
        const ControlRigBone list[] = {
            {env.N("tail"), -1, Transform3d::Identity(), false},
            {env.N("tip"), 0, Transform3d::Identity(), false},
        };
        auto made = ControlRigBones::Create(list, {}, env.allocator);
        if (!made) {
            return false;
        }

        bones = Move(made.Value());
        return Compile(target);
    }

    // --- 명령 --- 오류를 돌려준다.

    ErrorCode Add(const TestPackage& module, StringView name,
                  const RigElementKey& target = {}) noexcept {
        return AddControlRigModule(Context(), rig.object, module.object,
                                   name.IsEmpty() ? Name() : env.N(name), target, result)
            .Error();
    }

    ErrorCode Connect(StringView module, StringView connector,
                      std::initializer_list<RigElementKey> targets) noexcept {
        return ConnectControlRigModule(Context(), rig.object, env.N(module), env.N(connector),
                                       Span<const RigElementKey>(targets.begin(), targets.size()),
                                       result)
            .Error();
    }

    ErrorCode Disconnect(StringView module, StringView connector) noexcept {
        return DisconnectControlRigModule(Context(), rig.object, env.N(module), env.N(connector),
                                          result)
            .Error();
    }

    ErrorCode Remove(StringView module) noexcept {
        return RemoveControlRigModule(Context(), rig.object, env.N(module), result).Error();
    }

    ErrorCode MoveTo(StringView module, StringView parent, StringView before = {}) noexcept {
        return MoveControlRigModule(Context(), rig.object, env.N(module),
                                    parent.IsEmpty() ? Name() : env.N(parent),
                                    before.IsEmpty() ? Name() : env.N(before), result)
            .Error();
    }

    ErrorCode Rename(StringView module, StringView name) noexcept {
        return RenameControlRigModule(Context(), rig.object, env.N(module),
                                      name.IsEmpty() ? Name() : env.N(name), result)
            .Error();
    }

    ErrorCode Replace(StringView module, ObjectHandle target) noexcept {
        return ReplaceControlRigModule(Context(), rig.object, env.N(module), target, result)
            .Error();
    }

    // --- 목록 ---

    // 없으면 장면을 멈춘다.
    ControlRigModuleEntry& Module(StringView name) noexcept {
        const Name wanted = env.N(name);
        for (usize index = 0; index < Rig().modules.Size(); ++index) {
            if (Rig().modules[index].name == wanted) {
                return Rig().modules[index];
            }
        }

        platform::Fatal("Control rig test module is missing");
    }

    // 목록의 차례까지 견준다.
    bool ModulesAre(std::initializer_list<StringView> names) noexcept {
        bool isSame = Rig().modules.Size() == names.size();
        usize index = 0;
        for (const StringView name : names) {
            isSame = isSame && Rig().modules[index++].name == env.N(name);
        }

        return isSame;
    }

    bool HasParent(StringView module, StringView parent) noexcept {
        const Name found = Module(module).parent;
        return parent.IsEmpty() ? found.IsNone() : found == env.N(parent);
    }

    // 이은 것이 없으면 targets가 비어 있을 때 참이다.
    bool IsConnected(StringView module, StringView connector,
                     std::initializer_list<RigElementKey> targets) noexcept {
        for (const ControlRigModuleConnection& connection : Module(module).connections) {
            if (connection.connector != env.N(connector)) {
                continue;
            }

            bool isSame = connection.targets.Size() == targets.size() && targets.size() != 0;
            usize index = 0;
            for (const RigElementKey& target : targets) {
                isSame = isSame && connection.targets[index++].Key() == target;
            }

            return isSame;
        }

        return targets.size() == 0;
    }

    ControlRigModuleValue& Give(StringView module, StringView variable, RigValueType type,
                                Span<const double> numbers, StringView name = {}) noexcept {
        ControlRigModuleValue value(env.allocator);
        value.variable = env.N(variable);
        value.type = type;
        CHECK(value.value.numbers.TryAppend(numbers));
        if (!name.IsEmpty()) {
            CHECK(value.value.names.TryPushBack(env.N(name)));
        }

        Array<ControlRigModuleValue>& values = Module(module).values;
        CHECK(values.TryPushBack(Move(value)));
        return values[values.Size() - 1];
    }

    void Bind(StringView module, StringView variable, StringView sourceModule,
              StringView source) noexcept {
        ControlRigModuleBinding binding;
        binding.variable = env.N(variable);
        binding.sourceModule = sourceModule.IsEmpty() ? Name() : env.N(sourceModule);
        binding.sourceVariable = env.N(source);
        CHECK(Module(module).bindings.TryPushBack(binding));
    }

    ModuleListContent Content() noexcept {
        ModuleListContent content(env.allocator);
        for (usize index = 0; index < Rig().modules.Size(); ++index) {
            const ControlRigModuleEntry& module = Rig().modules[index];
            content.AddName(module.name);
            content.AddName(module.parent);
            content.AddNumber(module.rig.Handle() == leg.object ? 1.0 : 0.0);
            content.AddNumber(static_cast<double>(module.values.Size()));
            content.AddNumber(static_cast<double>(module.connections.Size()));
            content.AddNumber(static_cast<double>(module.bindings.Size()));
            for (const ControlRigModuleValue& value : module.values) {
                content.AddName(value.variable);
                for (const double number : value.value.numbers) {
                    content.AddNumber(number);
                }
            }

            for (const ControlRigModuleConnection& connection : module.connections) {
                content.AddName(connection.connector);
                for (const ControlRigTarget& target : connection.targets) {
                    content.AddNumber(static_cast<double>(target.kind));
                    content.AddName(target.name);
                }
            }

            for (const ControlRigModuleBinding& binding : module.bindings) {
                content.AddName(binding.variable);
                content.AddName(binding.sourceModule);
                content.AddName(binding.sourceVariable);
            }
        }

        return content;
    }

    // --- 바뀐 것 ---

    ControlRigModuleChange Change(ControlRigModuleChange::Kind kind, StringView module,
                                  StringView item = {}, const RigElementKey& target = {}) noexcept {
        return {kind, env.N(module), item.IsEmpty() ? Name() : env.N(item), target};
    }

    // 차례까지 견준다.
    bool ChangesAre(std::initializer_list<ControlRigModuleChange> changes) noexcept {
        bool isSame = result.changes.Size() == changes.size();
        usize index = 0;
        for (const ControlRigModuleChange& change : changes) {
            isSame = isSame && result.changes[index++] == change;
        }

        return isSame;
    }

    TestPackage leg;
    TestPackage toe;
    ControlRigModuleEditResult result;
    SharedPtr<const ControlRigBones> bones;
    const ObjectAccessContext access = Registry().OwnerAccess();

private:
    void AddSide(StringView name, StringView side, StringView parent,
                 StringView parentSide) noexcept {
        StringBuilder<> own(env.allocator);
        StringBuilder<> above(env.allocator);
        CHECK(own.TryAppendFormat("{}{}", name, side));
        CHECK(above.TryAppendFormat("{}{}", parent, parentSide));
        AddElement(rig, Kind::Bone, own.View(), Kind::Bone, above.View());
    }
};

} // namespace rocks::rig_tools_test
