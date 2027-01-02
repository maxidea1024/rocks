#include <ScreenCanvasScript/ScreenCanvasScriptBridge.h>

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Core/Math/Vector2.h>
#include <Core/Move.h>
#include <Object/PathTarget.h>
#include <Object/TypeRegistry.h>
#include <Platform/Memory.h>
#include <ScreenCanvasBase/ScreenCanvasComponent.generated.h>
#include <ScreenCanvasBase/ScreenCanvasComponent.h>
#include <ScreenCanvasBase/ScreenImageStyle.generated.h>
#include <ScreenCanvasBase/ScreenTrianglePoint.generated.h>
#include <ScriptRendering/ScriptRenderingBridge.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr LogCategory LogScreenCanvasScript{"ScreenCanvas"};

// 선언 하나다. ScreenCanvasScript.sparkbind.json5와 같아야 한다. 서술자는 수신자부터 적는다
// (Docs/Design/SparksVm 6a절).
struct CanvasFunction {
    StringView name;
    StringView member;
    Guid id;
    StringView descriptor;
};

constexpr uint64 CanvasIdHigh = 0x53435343ull;
constexpr CanvasFunction CanvasFunctions[] = {
    {"ScreenCanvasComponent.DrawRenderTarget",
     ".DrawRenderTarget",
     {CanvasIdHigh, 0x4452540001ull},
     "x,?<x>,v2,v2,st>void"},
    {"ScreenCanvasComponent.DrawDynamicMaterial",
     ".DrawDynamicMaterial",
     {CanvasIdHigh, 0x44444d0001ull},
     "x,?<x>,v2,v2,st>void"},
    {"ScreenCanvasComponent.DrawRenderTargetTriangles",
     ".DrawRenderTargetTriangles",
     {CanvasIdHigh, 0x4452545401ull},
     "x,?<x>,A<st>,e>void"},
    {"ScreenCanvasComponent.DrawDynamicMaterialTriangles",
     ".DrawDynamicMaterialTriangles",
     {CanvasIdHigh, 0x44444d5401ull},
     "x,?<x>,A<st>>void"},
    {"ScreenCanvasComponent.PaintRenderTarget",
     ".PaintRenderTarget",
     {CanvasIdHigh, 0x5052540001ull},
     "x,?<x>>void"},
};

// Ref 창의 자리다.
constexpr usize ReceiverRef = 0;
constexpr usize ValueRef = 1;
// position과 size가 쓰는 Scalar 수다.
constexpr usize PlacementScalars = 4;

Vec2 VectorAt(Span<const uint64> scalars, usize at) noexcept {
    return {static_cast<float>(platform::BitCast<double>(scalars[at])),
            static_cast<float>(platform::BitCast<double>(scalars[at + 1]))};
}

// VM의 struct 값을 C++ 값으로 옮긴다.
template <class T>
class CanvasStructReader {
public:
    Result<void> Open(ScriptHost& host) noexcept {
        auto lease = host.Registry().Types().AcquireValueType(TypeIdOf<T>(), TypeKind::Struct);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        auto layout = host.StructLayoutIndex(TypeIdOf<T>());
        if (!layout) {
            return Result<void>::Failure(layout.Error());
        }

        host_ = &host;
        lease_ = Move(lease.Value());
        layout_ = layout.Value();
        return Result<void>::Success();
    }

    // 오류: 다른 모양의 값 TypeMismatch.
    Result<void> Read(const sparks::VmBuffer* value, T& out, Allocator& allocator) noexcept {
        if (value == nullptr) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        return host_->WriteStructValue(PathTarget::Value(lease_, lease_.Struct(), &out, allocator),
                                       layout_, *value);
    }

private:
    ScriptHost* host_ = nullptr;
    TypeLease lease_;
    usize layout_ = 0;
};

// 링크가 타입을 맞췄으므로 모양이 다르면 계약 위반이다. 메모리가 모자라면 실행을 끝낸다.
sparks::VmFaultKind FailedArgument(ErrorCode error, sparks::VmHostCall& call) noexcept {
    if (error == ErrorCode::OutOfMemory) {
        call.Fail(error);
        return sparks::VmFaultKind::None;
    }

    return sparks::VmFaultKind::ContractViolation;
}

Result<void> ReadPoints(ScriptHost& host, const sparks::VmBuffer* value,
                        Array<ScreenTrianglePoint>& points, Allocator& allocator) noexcept {
    if (value == nullptr || value->kind != sparks::VmBufferKind::Array) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    if (value->count == 0) {
        return Result<void>::Success(); // 빈 배열은 원소의 배치가 없을 수 있다
    }

    if (value->keySlots != 0 || value->valueSlots != 1 ||
        value->valueBank != static_cast<uint8>(sparks::BytecodeBank::Buf)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    CanvasStructReader<ScreenTrianglePoint> reader;
    if (auto opened = reader.Open(host); !opened) {
        return opened;
    }

    if (auto sized = points.TryResize(value->count); !sized) {
        return sized;
    }

    for (uint32 index = 0; index < value->count; ++index) {
        const auto* const element = reinterpret_cast<const sparks::VmBuffer*>(
            static_cast<usize>(sparks::VmContainerElement(value, index)[0]));
        if (auto read = reader.Read(element, points[index], allocator); !read) {
            return read;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<UniquePtr<ScriptSessionBridge>>
ScreenCanvasScriptBridge::Create(Allocator& allocator, const ScriptEngineBridges& engine) noexcept {
    using Made = Result<UniquePtr<ScriptSessionBridge>>;
    auto made =
        UniquePtr<ScreenCanvasScriptBridge>::TryMake(allocator, allocator, *engine.rendering);
    return made ? Made::Success(UniquePtr<ScriptSessionBridge>(Move(made.Value())))
                : Made::Failure(made.Error());
}

ScriptSessionExtension ScreenCanvasScriptBridge::Extension() noexcept {
    return ScriptSessionExtension{ExtensionName, this, &ScreenCanvasScriptBridge::Install};
}

Result<void> ScreenCanvasScriptBridge::Install(void* context, ScriptSession& session,
                                               ScriptRuntime& runtime,
                                               StringBuilderBase& reason) noexcept {
    static_assert(sizeof(CanvasFunctions) / sizeof(CanvasFunctions[0]) ==
                  static_cast<usize>(Function::Count));
    ScreenCanvasScriptBridge& bridge = *static_cast<ScreenCanvasScriptBridge*>(context);
    if (bridge.session_ != nullptr && bridge.session_ != &session) {
        reason.Append("the screen canvas bridge already serves another script session");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 받는 값은 렌더링 bridge의 것이다.
    if (bridge.rendering_.Session() != &session) {
        reason.Append("the screen canvas bridge needs the script rendering bridge installed first "
                      "in the same session");
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    for (const CanvasFunction& function : CanvasFunctions) {
        ScriptHostFunctionDesc desc;
        desc.owner = TypeIdOf<ScreenCanvasComponent>();
        desc.id = function.id;
        desc.name = function.name;
        desc.context = &bridge;
        desc.bind = &ScreenCanvasScriptBridge::Bind;
        desc.call = &ScreenCanvasScriptBridge::Call;
        desc.access = ScriptAccess::World;
        if (auto defined = runtime.DefineHostFunction(desc); !defined) {
            reason.AppendFormat("the host function '{}' could not be defined ({})", desc.name,
                                ErrorCodeName(defined.Error()));
            return defined;
        }
    }

    bridge.session_ = &session;
    return Result<void>::Success();
}

Result<uint64> ScreenCanvasScriptBridge::Bind(void*, StringView name, StringView descriptor,
                                              TypeId typeArgument,
                                              StringBuilderBase& reason) noexcept {
    for (usize index = 0; index < static_cast<usize>(Function::Count); ++index) {
        // 파생 클래스로 부르면 앞 이름이 다르다. 주인과 ID는 링크가 이미 맞췄으므로 멤버만 본다.
        const CanvasFunction& function = CanvasFunctions[index];
        if (!name.EndsWith(function.member)) {
            continue;
        }

        if (typeArgument != TypeId{} || descriptor != function.descriptor) {
            reason.AppendFormat("'{}' is declared as '{}', but the bridge implements '{}'", name,
                                descriptor, function.descriptor);
            return Result<uint64>::Failure(ErrorCode::TypeMismatch);
        }

        return Result<uint64>::Success(index);
    }

    reason.AppendFormat("the screen canvas bridge has no host function named '{}'", name);
    return Result<uint64>::Failure(ErrorCode::NotFound);
}

template <class Body>
void ScreenCanvasScriptBridge::WithComponent(Function function, World& world, ObjectHandle receiver,
                                             Body&& body) noexcept {
    if (auto called = world.With<ScreenCanvasComponent>(receiver, body); !called) {
        Log::Warning(LogScreenCanvasScript, "Sparks '{Function}' did nothing: {Error}",
                     CanvasFunctions[static_cast<usize>(function)].name,
                     ErrorCodeName(called.Error()));
    }
}

sparks::VmFaultKind ScreenCanvasScriptBridge::DrawImage(Function function, World& world,
                                                        ObjectHandle receiver,
                                                        sparks::VmHostCall& call) noexcept {
    if (call.Scalars().Size() < PlacementScalars || call.Buffers().IsEmpty()) {
        return sparks::VmFaultKind::ContractViolation; // 묶을 때 맞췄다
    }

    ScreenImageStyle style;
    CanvasStructReader<ScreenImageStyle> reader;
    auto read = reader.Open(session_->Runtime()->Host());
    if (read) {
        read = reader.Read(call.Buffers()[0], style, allocator_);
    }

    if (!read) {
        return FailedArgument(read.Error(), call);
    }

    const Vec2 position = VectorAt(call.Scalars(), 0);
    const Vec2 size = VectorAt(call.Scalars(), 2);
    const uint64 value = call.Refs()[ValueRef];
    if (function == Function::DrawRenderTarget) {
        const auto target = rendering_.TargetOf(value);
        if (!target) {
            return sparks::VmFaultKind::ContractViolation;
        }

        WithComponent(function, world, receiver, [&](ScreenCanvasComponent& component) noexcept {
            component.DrawRenderTarget(target.Value(), position, size, style);
        });
        return sparks::VmFaultKind::None;
    }

    const auto material = rendering_.MaterialOf(value);
    if (!material) {
        return sparks::VmFaultKind::ContractViolation;
    }

    WithComponent(function, world, receiver, [&](ScreenCanvasComponent& component) noexcept {
        component.DrawDynamicMaterial(material.Value(), position, size, style);
    });
    return sparks::VmFaultKind::None;
}

sparks::VmFaultKind ScreenCanvasScriptBridge::DrawTriangles(Function function, World& world,
                                                            ObjectHandle receiver,
                                                            sparks::VmHostCall& call) noexcept {
    const bool isTarget = function == Function::DrawRenderTargetTriangles;
    if (call.Buffers().IsEmpty() || (isTarget && call.Scalars().IsEmpty())) {
        return sparks::VmFaultKind::ContractViolation; // 묶을 때 맞췄다
    }

    Array<ScreenTrianglePoint> points(allocator_);
    if (auto read = ReadPoints(session_->Runtime()->Host(), call.Buffers()[0], points, allocator_);
        !read) {
        return FailedArgument(read.Error(), call);
    }

    const uint64 value = call.Refs()[ValueRef];
    if (isTarget) {
        // enum은 선언한 차례의 번호로 온다. ScreenBlend는 값과 차례가 같다.
        const uint64 blend = call.Scalars()[0];
        const auto target = rendering_.TargetOf(value);
        if (!target || blend > static_cast<uint64>(ScreenBlend::AlphaHoldout)) {
            return sparks::VmFaultKind::ContractViolation;
        }

        WithComponent(function, world, receiver, [&](ScreenCanvasComponent& component) noexcept {
            component.DrawRenderTargetTriangles(target.Value(), points.View(),
                                                static_cast<ScreenBlend>(blend));
        });
        return sparks::VmFaultKind::None;
    }

    const auto material = rendering_.MaterialOf(value);
    if (!material) {
        return sparks::VmFaultKind::ContractViolation;
    }

    WithComponent(function, world, receiver, [&](ScreenCanvasComponent& component) noexcept {
        component.DrawDynamicMaterialTriangles(material.Value(), points.View());
    });
    return sparks::VmFaultKind::None;
}

sparks::VmFaultKind ScreenCanvasScriptBridge::Call(void* context, uint64 value,
                                                   sparks::VmHostCall& call) noexcept {
    ScreenCanvasScriptBridge& bridge = *static_cast<ScreenCanvasScriptBridge*>(context);
    World* const world = bridge.session_ != nullptr ? bridge.session_->BoundWorld() : nullptr;
    if (world == nullptr || value >= static_cast<uint64>(Function::Count) ||
        call.Refs().Size() <= ValueRef) {
        return sparks::VmFaultKind::ContractViolation; // 묶을 때 정했다
    }

    const auto function = static_cast<Function>(value);
    const ObjectHandle receiver =
        bridge.session_->Runtime()->Host().FromVm(call.Refs()[ReceiverRef]);
    switch (function) {
    case Function::DrawRenderTarget:
    case Function::DrawDynamicMaterial:
        return bridge.DrawImage(function, *world, receiver, call);
    case Function::DrawRenderTargetTriangles:
    case Function::DrawDynamicMaterialTriangles:
        return bridge.DrawTriangles(function, *world, receiver, call);
    default:
        break;
    }

    const auto target = bridge.rendering_.TargetOf(call.Refs()[ValueRef]);
    if (!target) {
        return sparks::VmFaultKind::ContractViolation;
    }

    bridge.WithComponent(function, *world, receiver,
                         [&](ScreenCanvasComponent& component) noexcept {
                             component.PaintRenderTarget(target.Value());
                         });
    return sparks::VmFaultKind::None;
}

} // namespace rocks
