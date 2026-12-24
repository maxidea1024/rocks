#include <Plume/PlumeBindingNames.h>

#include <Plume/PlumeAttributeBinding.h>

namespace rocks {

namespace {

constexpr StringView BindingParticlesNamespace = "Particles";
constexpr StringView BindingStackContextNamespace = "StackContext";
constexpr StringView BindingEmitterNamespace = "Emitter";
constexpr StringView BindingSystemNamespace = "System";
constexpr StringView BindingUserNamespace = "User";
constexpr StringView BindingPreviousSegment = "Previous";
constexpr StringView BindingSeparator = ".";

// name의 첫 마디가 space인가(UE IsInNameSpace — "space."로 시작, 대소문자 무시). 빈 space는 아니다.
bool BindingInNamespace(StringView name, StringView space) noexcept {
    if (space.IsEmpty() || name.ByteCount() <= space.ByteCount()) {
        return false;
    }

    return name.StartsWith(space) &&
           name.SliceBytes(space.ByteCount(), BindingSeparator.ByteCount()) == BindingSeparator;
}

// 첫 마디를 뗀 나머지다(BindingInNamespace가 참일 때만).
StringView BindingWithoutNamespace(StringView name, StringView space) noexcept {
    const usize skip = space.ByteCount() + BindingSeparator.ByteCount();
    return name.SliceBytes(skip, name.ByteCount() - skip);
}

// 입자로 풀리는가(UE bIsCachedParticleValue).
bool BindingIsParticle(PlumeBindingSource source, PlumeRendererSourceMode mode) noexcept {
    return source == PlumeBindingSource::ExplicitParticles ||
           (source == PlumeBindingSource::ImplicitFromSource &&
            mode == PlumeRendererSourceMode::Particles);
}

// 이미터 이름공간으로 풀리는가.
bool BindingIsEmitter(PlumeBindingSource source, PlumeRendererSourceMode mode) noexcept {
    return source == PlumeBindingSource::ExplicitEmitter ||
           (source == PlumeBindingSource::ImplicitFromSource &&
            mode == PlumeRendererSourceMode::Emitter);
}

// 마디 안에 Previous가 있는가(대소문자 무시, 마디 전체가 같을 때만).
bool BindingHasPreviousSegment(StringView name) noexcept {
    StringView rest = name;
    while (!rest.IsEmpty()) {
        StringView segment;
        StringView tail;
        if (!rest.Split(BindingSeparator, segment, tail)) {
            segment = rest;
            tail = StringView();
        }

        if (segment.ByteCount() == BindingPreviousSegment.ByteCount() &&
            segment.StartsWith(BindingPreviousSegment)) {
            return true;
        }

        rest = tail;
    }

    return false;
}

} // namespace

Result<void> PlumeSetBindingName(PlumeAttributeBinding& binding, StringView name,
                                 PlumeRendererSourceMode sourceMode,
                                 StringView emitterName) noexcept {
    const bool particles = BindingInNamespace(name, BindingParticlesNamespace);
    const bool stackContext = BindingInNamespace(name, BindingStackContextNamespace);
    const bool emitter = BindingInNamespace(name, BindingEmitterNamespace);
    const bool aliased = BindingInNamespace(name, emitterName);
    const bool system = BindingInNamespace(name, BindingSystemNamespace);
    const bool user = BindingInNamespace(name, BindingUserNamespace);
    const bool modeParticles = sourceMode == PlumeRendererSourceMode::Particles;
    const bool modeEmitter = sourceMode == PlumeRendererSourceMode::Emitter;

    StringView root = name;
    PlumeBindingSource source = binding.source;
    if ((stackContext || particles) && modeParticles) {
        root = BindingWithoutNamespace(name, particles ? BindingParticlesNamespace
                                                       : BindingStackContextNamespace);
        source = PlumeBindingSource::ImplicitFromSource;
    } else if ((stackContext || emitter) && modeEmitter) {
        root = BindingWithoutNamespace(name, emitter ? BindingEmitterNamespace
                                                     : BindingStackContextNamespace);
        source = PlumeBindingSource::ImplicitFromSource;
    } else if (aliased && modeEmitter) {
        root = BindingWithoutNamespace(name, emitterName);
        source = PlumeBindingSource::ImplicitFromSource;
    } else if (particles) {
        root = BindingWithoutNamespace(name, BindingParticlesNamespace);
        source = PlumeBindingSource::ExplicitParticles;
    } else if (emitter || aliased) {
        root = BindingWithoutNamespace(name, emitter ? BindingEmitterNamespace : emitterName);
        source = PlumeBindingSource::ExplicitEmitter;
    } else if (system) {
        source = PlumeBindingSource::ExplicitSystem;
    } else if (user) {
        source = PlumeBindingSource::ExplicitUser;
    }

    if (auto assigned = binding.rootName.TryAssign(root); !assigned) {
        return assigned;
    }

    binding.source = source;
    return Result<void>::Success();
}

Result<void> PlumeResolveBinding(const PlumeAttributeBinding& binding,
                                 PlumeRendererSourceMode sourceMode, StringView emitterName,
                                 PlumeResolvedBinding& out) noexcept {
    StringView root = binding.rootName.View();
    if (BindingInNamespace(root, emitterName)) {
        root = BindingWithoutNamespace(root, emitterName);
    }

    const bool particle = BindingIsParticle(binding.source, sourceMode);
    String name(out.parameterName.GetAllocator());
    if (!root.IsEmpty()) {
        StringView prefix;
        if (BindingIsEmitter(binding.source, sourceMode)) {
            prefix = emitterName;
        } else if (particle) {
            prefix = BindingParticlesNamespace;
        }

        if (!prefix.IsEmpty() && (!name.TryAppend(prefix) || !name.TryAppend(BindingSeparator))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (!name.TryAppend(root)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    out.parameterName = Move(name);
    out.particle = particle;
    out.bound = !root.IsEmpty();
    return Result<void>::Success();
}

Result<void> PlumeMakePreviousBinding(const PlumeAttributeBinding& source,
                                      PlumeRendererSourceMode sourceMode, StringView emitterName,
                                      PlumeAttributeBinding& out) noexcept {
    if (!out.type.TryAssign(source.type.View())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    out.source = PlumeBindingSource::ImplicitFromSource;
    StringView root = source.rootName.View();
    if (root.IsEmpty()) {
        out.rootName.Clear();
        return Result<void>::Success();
    }

    // 입자·이미터로 풀리는 binding은 rootName에 이름공간이 없으므로 그 이름공간을 붙인 완전한
    // 이름에 Previous를 넣는다(UE는 root 변수 "Particles.X"의 첫 마디 뒤 — 결과 root는
    // "Previous.X"이고 Explicit 소스도 지킨다, PUD203). 옛 이미터 이름 접두는 먼저 뗀다.
    StringView space;
    if (BindingIsParticle(source.source, sourceMode)) {
        space = BindingParticlesNamespace;
    } else if (BindingIsEmitter(source.source, sourceMode)) {
        space = BindingEmitterNamespace;
    }

    if (!space.IsEmpty() && BindingInNamespace(root, emitterName)) {
        root = BindingWithoutNamespace(root, emitterName);
    }

    const bool hasPrevious = BindingHasPreviousSegment(root);
    String previous(out.rootName.GetAllocator());
    StringView head;
    StringView tail;
    bool appended = true;
    if (!space.IsEmpty()) {
        appended = previous.TryAppend(space) && previous.TryAppend(BindingSeparator) &&
                   (hasPrevious || (previous.TryAppend(BindingPreviousSegment) &&
                                    previous.TryAppend(BindingSeparator))) &&
                   previous.TryAppend(root);
    } else if (hasPrevious) {
        appended = static_cast<bool>(previous.TryAppend(root));
    } else if (root.Split(BindingSeparator, head, tail)) {
        // System·User 이름은 이름공간 마디 뒤에 넣는다(UE와 같다).
        appended = previous.TryAppend(head) && previous.TryAppend(BindingSeparator) &&
                   previous.TryAppend(BindingPreviousSegment) &&
                   previous.TryAppend(BindingSeparator) && previous.TryAppend(tail);
    } else {
        appended = previous.TryAppend(BindingPreviousSegment) &&
                   previous.TryAppend(BindingSeparator) && previous.TryAppend(root);
    }

    if (!appended) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return PlumeSetBindingName(out, previous.View(), sourceMode, emitterName);
}

Result<void> PlumeResolveEmitterAlias(StringView name, StringView emitterName,
                                      String& out) noexcept {
    if (!BindingInNamespace(name, BindingEmitterNamespace)) {
        return out.TryAssign(name);
    }

    if (!out.TryAssign(emitterName) || !out.TryAppend(BindingSeparator) ||
        !out.TryAppend(BindingWithoutNamespace(name, BindingEmitterNamespace))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

} // namespace rocks
