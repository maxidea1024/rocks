#include <RenderBase/ShaderSet.h>

#include <Core/Assert.h>
#include <Platform/Atomics.h>
#include <ShaderCore/ShaderGlesBindingHeader.h>
#include <ShaderCore/ShaderParameterLayout.h>
#include <stdio.h>
#include <string.h>

// 셰이더 집합(Docs/Design/RenderBase 9.2절 RB3)이다. 규칙은 공개 헤더 주석을 따른다.
namespace rocks::render {

namespace shader_set_detail {

// 집합 epoch 발급기다(0은 쓰지 않는다).
uint64 nextEpoch = 0;

uint64 NewEpoch() noexcept {
    return platform::AtomicFetchAdd(&nextEpoch, uint64{1}) + 1;
}

uint64 PackHandle(graphics::ShaderHandle handle) noexcept {
    return (static_cast<uint64>(handle.slot.index) << 32) | handle.slot.generation;
}

graphics::ShaderHandle UnpackHandle(uint64 bits) noexcept {
    graphics::ShaderHandle handle;
    handle.slot.index = static_cast<uint32>(bits >> 32);
    handle.slot.generation = static_cast<uint32>(bits);
    return handle;
}

// 형식 backend가 장치 backend와 같은 코드 종류인가.
bool SameBackend(shader::ShaderBackend format, graphics::Backend device) noexcept {
    switch (format) {
    case shader::ShaderBackend::D3D12:
        return device == graphics::Backend::D3D12;
    case shader::ShaderBackend::D3D11:
        return device == graphics::Backend::D3D11;
    case shader::ShaderBackend::Vulkan:
        return device == graphics::Backend::Vulkan;
    case shader::ShaderBackend::Metal:
        return device == graphics::Backend::Metal;
    case shader::ShaderBackend::OpenGL:
        return device == graphics::Backend::OpenGL;
    }

    return false;
}

graphics::ShaderStage StageOf(uint32 stage) noexcept {
    switch (stage) {
    case shader::ShaderStagePixel:
        return graphics::ShaderStage::Pixel;
    case shader::ShaderStageCompute:
        return graphics::ShaderStage::Compute;
    default:
        return graphics::ShaderStage::Vertex;
    }
}

// 문제의 오류 값이다(Docs/Design/RenderBase 6.6절): 공급자 없음 UnsupportedCapability,
// 라이브러리·항목 byte 손상 CorruptData, 그 밖의 검사 실패 DependencyFailed.
ErrorCode ShaderSetProblemError(ShaderSetProblem problem) noexcept {
    switch (problem) {
    case ShaderSetProblem::NoProvider:
        return ErrorCode::UnsupportedCapability;
    case ShaderSetProblem::CorruptLibrary:
    case ShaderSetProblem::CorruptEntry:
        return ErrorCode::CorruptData;
    case ShaderSetProblem::None:
    case ShaderSetProblem::UnsupportedLibraryVersion:
    case ShaderSetProblem::WrongFormat:
    case ShaderSetProblem::TypeSetMismatch:
    case ShaderSetProblem::MissingEntry:
    case ShaderSetProblem::SignatureMismatch:
    case ShaderSetProblem::ProviderFailed:
        return ErrorCode::DependencyFailed;
    }

    return ErrorCode::DependencyFailed;
}

} // namespace shader_set_detail

using namespace shader_set_detail;

const char* ShaderSetStateName(ShaderSetState state) noexcept {
    switch (state) {
    case ShaderSetState::Closed:
        return "Closed";
    case ShaderSetState::WaitingForProvider:
        return "WaitingForProvider";
    case ShaderSetState::Ready:
        return "Ready";
    case ShaderSetState::Failed:
        return "Failed";
    case ShaderSetState::Retired:
        return "Retired";
    }

    return "Unknown";
}

const char* ShaderSetProblemName(ShaderSetProblem problem) noexcept {
    switch (problem) {
    case ShaderSetProblem::None:
        return "None";
    case ShaderSetProblem::CorruptLibrary:
        return "CorruptLibrary";
    case ShaderSetProblem::UnsupportedLibraryVersion:
        return "UnsupportedLibraryVersion";
    case ShaderSetProblem::WrongFormat:
        return "WrongFormat";
    case ShaderSetProblem::TypeSetMismatch:
        return "TypeSetMismatch";
    case ShaderSetProblem::MissingEntry:
        return "MissingEntry";
    case ShaderSetProblem::SignatureMismatch:
        return "SignatureMismatch";
    case ShaderSetProblem::CorruptEntry:
        return "CorruptEntry";
    case ShaderSetProblem::NoProvider:
        return "NoProvider";
    case ShaderSetProblem::ProviderFailed:
        return "ProviderFailed";
    }

    return "Unknown";
}

ShaderSet::ShaderSet(const ShaderSetDesc& desc) noexcept
    : allocator_(*desc.allocator), desc_(desc), epoch_(NewEpoch()), bytes_(*desc.allocator),
      entries_(*desc.allocator) {
}

ShaderSet::~ShaderSet() noexcept {
    ROCKS_ASSERT(leases_ == 0);
}

Result<void> ShaderSet::FailWith(ShaderSetProblem problem, const char* detail) noexcept {
    problem_ = problem;
    SetState(ShaderSetState::Failed);
    snprintf(detail_, sizeof(detail_), "%s", detail);
    entries_.Clear();
    view_.Close();
    return Result<void>::Failure(ShaderSetProblemError(problem));
}

void ShaderSet::Settle() noexcept {
    settled_.Signal();
}

Result<void> ShaderSet::OpenCooked(Array<uint8>&& library) noexcept {
    platform::LockGuard lock(gate_);
    if (State() != ShaderSetState::Closed) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    bytes_ = Move(library);
    return Validate();
}

Result<void> ShaderSet::OpenFromProvider(ShaderProvider* provider) noexcept {
    {
        platform::LockGuard lock(gate_);
        if (State() != ShaderSetState::Closed) {
            return Result<void>::Failure(ErrorCode::Busy);
        }

        if (provider == nullptr) {
            char detail[160];
            snprintf(detail, sizeof(detail),
                     "format %.*s needs a development shader provider and this executable has none",
                     static_cast<int>(desc_.formatId.ByteCount()), desc_.formatId.Data());
            return FailWith(ShaderSetProblem::NoProvider, detail);
        }

        SetState(ShaderSetState::WaitingForProvider);
        settled_.Reset();
    }

    ShaderProvisionRequest request;
    request.formatId = desc_.formatId;
    request.library = desc_.library;
    request.registry = desc_.registry;
    auto requested = provider->RequestLibrary(request, *this);
    if (!requested) {
        platform::LockGuard lock(gate_);
        auto failed = FailWith(ShaderSetProblem::ProviderFailed,
                               "the shader provider refused the library request");
        (void)failed;
        Settle();
        return requested;
    }

    platform::LockGuard lock(gate_);
    if (State() == ShaderSetState::Failed) {
        return Result<void>::Failure(ShaderSetProblemError(problem_));
    }

    return Result<void>::Success();
}

void ShaderSet::CompleteProvision(Result<void> outcome, Array<uint8>&& library,
                                  StringView diagnostics) noexcept {
    platform::LockGuard lock(gate_);
    if (State() != ShaderSetState::WaitingForProvider) {
        return;
    }

    if (!outcome) {
        char detail[sizeof(detail_)];
        snprintf(detail, sizeof(detail), "shader provider failed: %.*s",
                 static_cast<int>(diagnostics.ByteCount() < 200 ? diagnostics.ByteCount() : 200),
                 diagnostics.Data());
        auto failed = FailWith(ShaderSetProblem::ProviderFailed, detail);
        (void)failed;
        Settle();
        return;
    }

    bytes_ = Move(library);
    auto validated = Validate();
    (void)validated;
    Settle();
}

ShaderSetState ShaderSet::WaitUntilSettled() noexcept {
    (void)settled_.Wait();
    return State();
}

ShaderSetState ShaderSet::State() const noexcept {
    return static_cast<ShaderSetState>(state_.Load<platform::MemoryOrder::Acquire>());
}

// gate_를 잡고 부른다. 항목 표를 채운 뒤에 Ready를 적으므로, 잠금 없이 Ready를 본 스레드는 채워진
// 표를 본다.
void ShaderSet::SetState(ShaderSetState state) noexcept {
    state_.Store<platform::MemoryOrder::Release>(static_cast<uint32>(state));
}

ShaderSetProblem ShaderSet::Problem() const noexcept {
    platform::LockGuard lock(gate_);
    return problem_;
}

StringView ShaderSet::ProblemDetail() const noexcept {
    platform::LockGuard lock(gate_);
    return StringView(detail_);
}

// gate_를 잡고 부른다. bytes_를 열어 9.2절 검사를 하고 항목 표를 만든다.
Result<void> ShaderSet::Validate() noexcept {
    if (desc_.device == nullptr || desc_.registry == nullptr || !desc_.registry->IsFrozen()) {
        return FailWith(ShaderSetProblem::WrongFormat,
                        "shader set needs a device and a frozen shader type registry");
    }

    char detail[sizeof(detail_)];
    const shader::ShaderReadStatus opened = view_.Open(bytes_.View());
    if (!opened) {
        snprintf(detail, sizeof(detail), "shader library cannot be read: %s", opened.reason);
        return FailWith(opened.error == shader::ShaderReadError::UnsupportedVersion
                            ? ShaderSetProblem::UnsupportedLibraryVersion
                            : ShaderSetProblem::CorruptLibrary,
                        detail);
    }

    const shader::ShaderFormatFacts& facts = view_.Facts();
    if (facts.FormatId() != desc_.formatId || view_.Kind() != desc_.library ||
        !SameBackend(facts.backend, desc_.device->Info().backend)) {
        snprintf(detail, sizeof(detail),
                 "shader library is %s %.*s but the set expects %s %.*s for a %s device",
                 shader::ShaderLibraryKindName(view_.Kind()),
                 static_cast<int>(facts.FormatId().ByteCount()), facts.FormatId().Data(),
                 shader::ShaderLibraryKindName(desc_.library),
                 static_cast<int>(desc_.formatId.ByteCount()), desc_.formatId.Data(),
                 graphics::BackendName(desc_.device->Info().backend));
        return FailWith(ShaderSetProblem::WrongFormat, detail);
    }

    if (!(view_.TypeSetHash() == desc_.registry->TypeSetDigest())) {
        return FailWith(ShaderSetProblem::TypeSetMismatch,
                        "shader library was cooked for a different shader type set than this "
                        "executable registers");
    }

    // 항목 표와 바인딩 layout이다.
    entries_.Clear();
    if (!entries_.TryReserve(view_.EntryCount())) {
        auto failed = FailWith(ShaderSetProblem::CorruptLibrary, "out of memory");
        (void)failed;
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 index = 0; index < view_.EntryCount(); ++index) {
        (void)entries_.TryPushBack(EntryState(allocator_));
        EntryState& state = entries_[index];
        state.record = view_.Entry(index);
        const Span<const uint8> layout =
            view_.Value(state.record, shader::ShaderLibraryValueBindingLayout);
        const shader::ShaderReadStatus decoded =
            shader::DecodeShaderBindingLayout(layout, state.layout);
        if (!decoded || state.layout.stage != state.record.stage) {
            const StringView name = view_.TypeName(state.record.key.nameHash);
            snprintf(
                detail, sizeof(detail), "shader %.*s permutation %u has a bad binding layout: %s",
                static_cast<int>(name.ByteCount()), name.Data(), state.record.key.permutationId,
                decoded ? "stage differs from the entry" : decoded.reason);
            return FailWith(ShaderSetProblem::CorruptEntry, detail);
        }
    }

    // 완결성과 서명이다(개발 전용 항목은 검사하지 않는다 — 9.2절).
    Array<shader::ShaderLibraryCombination> combinations(allocator_);
    if (!shader::EnumerateShaderLibraryCombinations(desc_.registry->Types(),
                                                    desc_.registry->VertexInputTypes(), facts,
                                                    desc_.library, false, combinations)) {
        return FailWith(ShaderSetProblem::WrongFormat,
                        "shader set cannot enumerate the registered shader types (vertex input "
                        "types or permutation domains are invalid)");
    }

    for (const shader::ShaderLibraryCombination& combination : combinations) {
        shader::ShaderLibraryEntry entry;
        const StringView name = combination.type->name;
        if (!view_.Find(shader::ShaderLibraryCombinationKey(combination), entry)) {
            snprintf(detail, sizeof(detail),
                     "shader library has no entry for %.*s vertex input %llu permutation %u",
                     static_cast<int>(name.ByteCount()), name.Data(),
                     static_cast<unsigned long long>(combination.vertexInputType),
                     combination.permutationId);
            return FailWith(ShaderSetProblem::MissingEntry, detail);
        }

        const ContentHash signature =
            shader::ShaderParameterLayoutSignature(combination.type->parameterLayouts);
        if (!(entry.layoutSignature == signature) || entry.stage != combination.type->stage) {
            snprintf(detail, sizeof(detail),
                     "shader %.*s permutation %u was cooked with a different parameter layout "
                     "signature or stage than this executable",
                     static_cast<int>(name.ByteCount()), name.Data(), combination.permutationId);
            return FailWith(ShaderSetProblem::SignatureMismatch, detail);
        }
    }

    problem_ = ShaderSetProblem::None;
    detail_[0] = '\0';
    SetState(ShaderSetState::Ready);
    return Result<void>::Success();
}

Result<uint32> ShaderSet::FindEntry(uint64 typeNameHash, shader::VertexInputTypeId vertexInputType,
                                    uint32 permutationId) const noexcept {
    return FindMaterialEntry(0, typeNameHash, vertexInputType, permutationId);
}

Result<uint32> ShaderSet::FindMaterialEntry(uint64 bundleId, uint64 typeNameHash,
                                            shader::VertexInputTypeId vertexInputType,
                                            uint32 permutationId) const noexcept {
    platform::LockGuard lock(gate_);
    if (State() != ShaderSetState::Ready) {
        return Result<uint32>::Failure(ErrorCode::NotReady);
    }

    // 항목 표는 키 순이다(ShaderLibraryView 규칙) — 이진 탐색.
    const shader::ShaderLibraryKey key{bundleId, typeNameHash, vertexInputType, permutationId};
    usize low = 0;
    usize high = entries_.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        const shader::ShaderLibraryKey& candidate = entries_[middle].record.key;
        if (shader::ShaderLibraryKeyLess(candidate, key)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    if (low < entries_.Size() && entries_[low].record.key == key) {
        return Result<uint32>::Success(static_cast<uint32>(low));
    }

    return Result<uint32>::Failure(ErrorCode::NotFound);
}

bool ShaderSet::ContainsBundle(uint64 bundleId) const noexcept {
    platform::LockGuard lock(gate_);
    if (State() != ShaderSetState::Ready) {
        return false;
    }

    // 키는 묶음 id가 맨 앞이다(ShaderLibraryKeyLess) — 묶음 id의 첫 항목을 이진 탐색한다.
    usize low = 0;
    usize high = entries_.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (entries_[middle].record.key.bundleId < bundleId) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < entries_.Size() && entries_[low].record.key.bundleId == bundleId;
}

const char* MaterialBundleProvisionName(MaterialBundleProvision state) noexcept {
    switch (state) {
    case MaterialBundleProvision::Unknown:
        return "Unknown";
    case MaterialBundleProvision::Pending:
        return "Pending";
    case MaterialBundleProvision::Ready:
        return "Ready";
    case MaterialBundleProvision::Failed:
        return "Failed";
    }

    return "unknown";
}

const shader::ShaderLibraryEntry* ShaderSet::Entry(uint32 entry) const noexcept {
    return entry < entries_.Size() ? &entries_[entry].record : nullptr;
}

const shader::ShaderBindingLayout* ShaderSet::BindingLayout(uint32 entry) const noexcept {
    return entry < entries_.Size() ? &entries_[entry].layout : nullptr;
}

bool ShaderSet::EntryFeaturesSupported(uint32 entry) const noexcept {
    return entry < entries_.Size() && FeaturesSupported(entries_[entry]);
}

bool ShaderSet::FeaturesSupported(const EntryState& state) const noexcept {
    const uint32 features = state.record.runtimeFeatures;
    const graphics::DeviceFeatures& device = desc_.device->Caps().features;
    // 64비트 텍스처는 셰이더가 기능 비트로 알리지 않으므로 바인딩에서 본다.
    for (usize index = 0; !device.atomic64 && index < state.layout.resources.Size(); ++index) {
        if (state.layout.resources[index].component == shader::ShaderComponentType::Uint64) {
            return false;
        }
    }

    if ((features & shader::ShaderFeatureVertexViewportLayerOutput) != 0 &&
        !device.vertexViewportLayerOutput) {
        return false;
    }

    // PS 표본 번호 입력은 표본 빈도 shading이 되는 장치만 받는다(ShaderSystem 7.2절 7항 개정 77).
    if ((features & shader::ShaderFeatureSampleRateShading) != 0 && !device.sampleRateShading) {
        return false;
    }

    // PS storage image 쓰기는 PS 저장 쓰기가 되는 장치만 받는다(ShaderSystem 7.2절 13항 개정 88).
    if ((features & shader::ShaderFeaturePixelStorage) != 0 && !device.pixelStores) {
        return false;
    }

    // RayQuery는 광선 추적이 되는 장치만 받는다(Docs/Design/RayScene 3장).
    if ((features & shader::ShaderFeatureRayQuery) != 0 && !device.rayQuery) {
        return false;
    }

    // wave 크기 32는 그 크기로 고정할 수 있는 장치만 받는다(Docs/Design/Polyte 13.6절).
    if ((features & shader::ShaderFeatureWaveSize32) != 0 && !device.waveSize32) {
        return false;
    }

    // PS 진단 버퍼는 그 자리를 묶는 장치만 받는다(RenderBase 9.11절 6항 — 읽기·비우기는 엔진 셰이더
    // SL2).
    return (features & shader::ShaderFeatureDebugPixelUav) == 0 || device.pixelDebugBuffer;
}

Result<graphics::ShaderHandle>
ShaderSet::DeviceShader(uint32 entry, graphics::PipelineCompileContext* compile) noexcept {
    const EntryState* state = nullptr;
    {
        platform::LockGuard lock(gate_);
        if (retired_) {
            return Result<graphics::ShaderHandle>::Failure(ErrorCode::Destroyed);
        }

        if (State() != ShaderSetState::Ready) {
            return Result<graphics::ShaderHandle>::Failure(ErrorCode::NotReady);
        }

        if (entry >= entries_.Size()) {
            return Result<graphics::ShaderHandle>::Failure(ErrorCode::InvalidArgument);
        }

        state = &entries_[entry];
    }

    uint64* published = &const_cast<EntryState*>(state)->published;
    const uint64 existing = platform::AtomicLoad<platform::MemoryOrder::Acquire>(published);
    if (existing != 0) {
        return Result<graphics::ShaderHandle>::Success(UnpackHandle(existing));
    }

    if (!FeaturesSupported(*state)) {
        return Result<graphics::ShaderHandle>::Failure(ErrorCode::Unsupported);
    }

    // 잠금 밖에서 만든다(UE ShaderResource.cpp의 지연 생성과 같다).
    graphics::ShaderCodeDesc code;
    code.kind = graphics::ShaderCodeKindOf(desc_.device->Info().backend);
    code.stage = StageOf(state->record.stage);
    code.code = view_.Value(state->record, shader::ShaderLibraryValueCode);
    code.bindingLayout = view_.Value(state->record, shader::ShaderLibraryValueBindingLayout);
    if (code.kind == graphics::ShaderCodeKind::Essl) {
        code.glesBindingHeader =
            view_.Value(state->record, shader::ShaderLibraryValueGlesCopyTable);
    }

    if ((state->record.runtimeFeatures & shader::ShaderFeatureWaveSize32) != 0) {
        code.waveSize = graphics::RequiredWaveSize;
    }

    code.compile = compile;
    auto created = desc_.device->CreateShader(code);
    if (!created) {
        return created;
    }

    uint64 expected = 0;
    const uint64 bits = PackHandle(created.Value());
    platform::LockGuard lock(gate_);
    if (retired_) {
        desc_.device->Retire(created.Value());
        return Result<graphics::ShaderHandle>::Failure(ErrorCode::Destroyed);
    }

    if (!platform::AtomicCompareExchangeStrong<platform::MemoryOrder::AcquireRelease,
                                               platform::MemoryOrder::Acquire>(published, expected,
                                                                               bits)) {
        // 경쟁에서 졌다: 게시된 것을 쓰고 만든 것은 놓는다(9.2절).
        desc_.device->Retire(created.Value());
        return Result<graphics::ShaderHandle>::Success(UnpackHandle(expected));
    }

    ++publishedCount_;
    return created;
}

uint32 ShaderSet::PublishedShaders() const noexcept {
    platform::LockGuard lock(gate_);
    return publishedCount_;
}

bool ShaderSet::TryAcquireLease() noexcept {
    platform::LockGuard lock(gate_);
    if (retired_ || State() != ShaderSetState::Ready) {
        return false;
    }

    ++leases_;
    return true;
}

void ShaderSet::ReleaseLease() noexcept {
    platform::LockGuard lock(gate_);
    ROCKS_ASSERT(leases_ > 0);
    if (leases_ > 0) {
        --leases_;
    }
}

uint32 ShaderSet::LeaseCount() const noexcept {
    platform::LockGuard lock(gate_);
    return leases_;
}

void ShaderSet::Retire() noexcept {
    platform::LockGuard lock(gate_);
    if (retired_) {
        return;
    }

    retired_ = true;
    // 장치 셰이더를 놓기 전에 적는다. 나중에 적으면, 놓은 셰이더를 장치가 거절한 것을 본 작업
    // 스레드가 집합은 아직 Ready라고 읽어 셰이더의 잘못으로 기억한다.
    if (State() == ShaderSetState::Ready) {
        SetState(ShaderSetState::Retired);
    }

    for (EntryState& state : entries_) {
        const uint64 bits = platform::AtomicExchange(&state.published, uint64{0});
        if (bits != 0) {
            desc_.device->Retire(UnpackHandle(bits));
        }
    }
}

} // namespace rocks::render
