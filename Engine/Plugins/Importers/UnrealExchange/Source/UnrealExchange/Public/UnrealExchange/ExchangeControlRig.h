#pragma once

#include <ControlRig/ControlRigConnector.h>
#include <ControlRig/ControlRigControl.h>
#include <ControlRig/ControlRigElement.h>
#include <ControlRig/ControlRigVariable.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Text/String.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/ObjectRegistry.h>
#include <UnrealExchange/ExchangeControlRigModule.h>
#include <UnrealExchange/ExchangeControlRigModuleRig.h>
#include <UnrealExchange/ExchangeControlRigNodes.h>
#include <UnrealExchange/ExchangeMeshSource.h>
#include <UnrealExchange/ExchangeSettings.h>

// 교환 Control Rig(UE UControlRigBlueprint, UControlRigRuntimeAsset) → ControlRig
// 변환이다(Docs/Design/UnrealExchange 27.4절). 임포터 unreal_control_rig가 문서를 검사한 뒤 값을
// 모두 읽고(Build), 성공하면 출력에 쓴다(Write). 계층, 컨트롤, 커넥터, 변수, 이벤트
// 그래프, 함수, 조립 rig의 모듈을 옮긴다. 옮기지 못한 노드가 있으면 이벤트의 실행 줄을
// 끊는다(27.9절). 그래프가 없어도 빈 주 그래프를 둔다. 주 그래프가 없으면 컴파일되지 않는다.
//
//   ExchangeControlRigInput input{&asset, &options->references, &context.Registry(),
//                                 context.Access()};
//   ExchangeControlRig rig(allocator);
//   ExchangeMeshFailure failure;
//   if (auto built = rig.Build(input, failure); !built) { ... }
//   // rigs[i]는 rig.Modules()[i].rig를 연 것이다. 조립 rig가 아니면 비어 있다.
//   return rig.Write(context.Registry(), context.Access(), output, rigs.View());
namespace rocks {

class ControlRig;
class ControlRigDocumentNodeRegistry;
class ControlRigFunctionSource;

// 경고와 오류의 detail이다. 모르는 settings 키는 ExchangeUnknownSettingDetail을 쓴다.
enum class ExchangeControlRigRow : uint32 {
    // 미리 보기 메시와 본을 가져온 에셋이다.
    Sources = 0,
    // data의 뿌리와 rigType이다.
    Rig = 1,
    Elements = 2,
    Controls = 3,
    Connectors = 4,
    Variables = 5,
    Types = 6,
    Graphs = 7,
    // 모듈과 그 연결이다.
    Modules = 8
};

// UE EControlRigType이다.
enum class ExchangeControlRigType : uint8 {
    IndependentRig,
    RigModule,
    ModularRig
};

struct ExchangeControlRigInput {
    // ControlRig 교환 에셋(Ready)이다.
    const ExchangeAsset* asset = nullptr;
    // 참조로 걸 대상이다. null이면 비운다.
    const OrderedMap<String, AssetId>* references = nullptr;
    // Name pool이 있어야 한다.
    ObjectRegistry* registry = nullptr;
    ObjectAccessContext access{};
    // 그래프를 만들고 확인할 때 쓰는 노드의 등록표다. Update를 마친 것이고 이름 pool이 registry의
    // 것과 같아야 한다. null이면 등록표를 새로 만든다. 노드가 많아 비싸므로 rig를 여럿 읽을 때는
    // 하나를 함께 쓴다.
    const ControlRigDocumentNodeRegistry* documentNodes = nullptr;
    // references에 있는 다른 rig의 문서를 찾는 곳이다. 그 rig들이 부르는 rig의 것도 있어야 한다.
    // null이면 다른 rig의 함수를 부르는 노드를 옮기지 못한다.
    const ControlRigFunctionSource* functions = nullptr;
    // 조립 rig가 끼울 rig를 미리 본 것이다. 쓸 수 없는 rig의 모듈은 뺀다. 여기에 없는 rig는 쓸 수
    // 있다고 본다.
    Span<const ExchangeControlRigModuleRig> moduleRigs;
};

// 스레드: Registry의 소유 스레드 전용이다. 복사하지 않는다.
class ROCKS_UNREALEXCHANGE_API ExchangeControlRig {
public:
    explicit ExchangeControlRig(Allocator& allocator) noexcept;
    ExchangeControlRig(const ExchangeControlRig&) = delete;
    ExchangeControlRig& operator=(const ExchangeControlRig&) = delete;

    // 덤프를 읽는다. 한 객체에 한 번만 부른다.
    //
    // 경고(detail은 ExchangeControlRigRow, 무엇인지는 로그에 남는다): Rocks에 없는 요소,
    // 메타데이터, 커넥터 규칙, 변수와 함수 핀의 타입, 끼울 수 없는 모듈과 그 값, 이음, 연결을 뺌,
    // 그대로 옮기지 못한 값, 모르는 키 — UnsupportedSetting. 옮기지 못한 노드 —
    // UntranslatedRigNode(detail은 ExchangeRigNodeProblem). 그 때문에 이벤트의 실행 줄을 끊음 —
    // RigDisabled(detail은 그런 노드의 수). references에 없는 미리 보기 메시와 본의 에셋을 비움,
    // rig가 없는 모듈을 뺌 — MissingUnrealDependency. UE 편집기에서만 쓰는 컨트롤 설정과 모듈 rig의
    // 미리 보기 요소는 로그에만 남긴다.
    //
    // 오류(failure의 코드 / 오류): 호출 계약(asset이나 registry가 없음, Control Rig가 아님, 두 번
    // 부름) InvalidSource / InvalidArgument, 덤프의 형식 CorruptBundle / CorruptData. 할당 실패는
    // 코드 없이 OutOfMemory다.
    Result<void> Build(const ExchangeControlRigInput& input, ExchangeMeshFailure& failure) noexcept;

    // output(ControlRig)의 모든 값과 그래프를 바꾸고 프로그램은 비운다. 읽은
    // 값을 옮기므로 Build 뒤 한 번만 부른다. moduleRigs는 Modules()의 차례로 그 rig(ControlRig)를
    // 연 것이다. 오류: 그 수가 다름 InvalidArgument, output이 ControlRig가 아니거나 쓸 수 없음,
    // Registry 오류, OutOfMemory. 실패하면 일부만 쓴 상태로 남을 수 있다.
    Result<void> Write(ObjectRegistry& registry, const ObjectAccessContext& access,
                       ObjectHandle output, Span<const ObjectHandle> moduleRigs = {}) noexcept;

    ExchangeControlRigType Type() const noexcept {
        return type_;
    }

    Span<const ControlRigElement> Elements() const noexcept {
        return elements_.View();
    }

    Span<const ControlRigControl> Controls() const noexcept {
        return controls_.View();
    }

    Span<const ControlRigConnector> Connectors() const noexcept {
        return connectors_.View();
    }

    Span<const ControlRigVariable> Variables() const noexcept {
        return variables_.View();
    }

    // 부모는 언제나 이 목록에 있다. 차례는 UE의 것이다.
    Span<const ExchangeControlRigModule> Modules() const noexcept {
        return modules_.View();
    }

    AssetId PreviewMesh() const noexcept {
        return previewMesh_;
    }

    AssetId SkeletonSource() const noexcept {
        return skeletonSource_;
    }

    // 그래프를 얼마나 옮겼는지다. 조립 rig의 그래프는 옮기지 않으므로 0이다.
    const ExchangeControlRigNodes& Nodes() const noexcept {
        return nodes_;
    }

    // key는 input.asset의 문서를 가리킨다.
    Span<const ExchangeSettingWarning> Warnings() const noexcept {
        return warnings_.View();
    }

private:
    friend struct ExchangeControlRigBuilder;

    // modules_[index]를 output의 목록 끝에 더한다. rig는 output을 고치려고 연 것이다.
    Result<void> WriteModule(ObjectRegistry& registry, const ObjectAccessContext& access,
                             ObjectHandle output, ControlRig& rig, usize index,
                             ObjectHandle moduleRig) noexcept;

    Allocator* allocator_;
    bool started_ = false;
    ExchangeControlRigType type_ = ExchangeControlRigType::IndependentRig;
    Array<ControlRigElement> elements_;
    Array<ControlRigControl> controls_;
    Array<ControlRigConnector> connectors_;
    Array<ControlRigVariable> variables_;
    Array<ExchangeControlRigModule> modules_;
    nodegraph::GraphDocument document_;
    nodegraph::GraphDocumentLayout layout_;
    ExchangeControlRigNodes nodes_;
    AssetId previewMesh_;
    AssetId skeletonSource_;
    Array<ExchangeSettingWarning> warnings_;
};

} // namespace rocks
