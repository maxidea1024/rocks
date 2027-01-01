#include <PlumeCompiler/PlumeSystemCompileKey.h>

#include "PlumeCompilerAllocator.h"
#include "PlumeSystemCompileKeyBytes.h"

#include <ContentHashing/ContentHasher.h>
#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <NodeGraph/GraphSemantic.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Platform/Memory.h>
#include <Plume/PlumeCompiledFormat.h>
#include <Plume/PlumeEngineConstants.h>
#include <Plume/PlumePortClassDesc.h>
#include <Plume/PlumePortFunction.h>
#include <Plume/PlumePortGpuDesc.h>
#include <Plume/PlumePortGpuFunction.h>
#include <Plume/PlumePortRegistry.h>
#include <Plume/PlumeTypeLayout.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeCompiler/PlumeCompileMessageBytes.h>
#include <PlumeCompiler/PlumeCompilerVersion.h>
#include <PlumeSchema/PlumeCallNodeProperties.h>
#include <PlumeSchema/PlumeCallNodeProperties.generated.h>
#include <PlumeSchema/PlumeCollectionReads.h>
#include <PlumeSchema/PlumeNodeKind.h>
#include <PlumeSchema/PlumePinType.h>
#include <PlumeVm/PlumeVmProgram.h>

namespace rocks {

namespace {

constexpr StringView CompileKeyMagic = "PlumeSystemCompileKey";
// 마커 bit다(06.12.11 PU4e4 구현 결정 차례 2).
constexpr uint32 CompileKeyOptimizeBit = 1u << 0;
constexpr uint32 CompileKeyRapidIterationBit = 1u << 1;
constexpr uint32 CompileKeyTrimBit = 1u << 2;
constexpr uint32 CompileKeyCompressBit = 1u << 3;
// 다듬기 때만 결과에 영향이 있어 그때만 켠다(9.15.6절).
constexpr uint32 CompileKeyIgnoreParticleReadsBit = 1u << 4;
// 활성 이미터 문서 있음·없음 마커다.
constexpr uint32 CompileKeyDocumentMissing = 0;
constexpr uint32 CompileKeyDocumentPresent = 1;
// 이름 기록의 이름 길이 칸 크기다(기록은 이름 문자열로 시작한다).
constexpr usize CompileKeyLengthBytes = sizeof(uint32);
// 읽는 컬렉션의 찾기 답 종류다(Docs/Design/Plume/12-GameplayIntegration/
// 12.11-Pu11a1CollectionCompile.ko.md 12.11.8절).
constexpr uint32 CompileKeyCollectionFound = 0;
constexpr uint32 CompileKeyCollectionMissing = 1;
constexpr uint32 CompileKeyCollectionAmbiguous = 2;
constexpr uint32 CompileKeyCollectionInvalid = 3;

// 키 byte를 쌓는다. 쓰기는 할당 실패면 거짓이다.
struct CompileKeyWriter {
    explicit CompileKeyWriter(Array<uint8>& outIn) noexcept : out(outIn) {
    }

    bool Raw(Span<const uint8> bytes) noexcept {
        return static_cast<bool>(out.TryAppend(bytes));
    }

    bool U32(uint32 value) noexcept {
        const uint8 bytes[] = {static_cast<uint8>(value), static_cast<uint8>(value >> 8),
                               static_cast<uint8>(value >> 16), static_cast<uint8>(value >> 24)};
        return Raw(Span<const uint8>(bytes, sizeof(bytes)));
    }

    bool I32(int32 value) noexcept {
        return U32(static_cast<uint32>(value));
    }

    bool U64(uint64 value) noexcept {
        return U32(static_cast<uint32>(value)) && U32(static_cast<uint32>(value >> 32));
    }

    bool Bool(bool value) noexcept {
        return U32(value ? 1 : 0);
    }

    bool Bytes(Span<const uint8> bytes) noexcept {
        return U32(static_cast<uint32>(bytes.Size())) && Raw(bytes);
    }

    bool Text(StringView text) noexcept {
        return Bytes(
            Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()));
    }

    bool Id(const Guid& value) noexcept {
        return U64(value.high) && U64(value.low);
    }

    bool Hash(const ContentHash& hash) noexcept {
        return Raw(Span<const uint8>(hash.bytes, ContentHash::Bytes));
    }

    Array<uint8>& out;
};

// 기록 하나의 이름(기록 처음의 문자열)이다.
StringView CompileKeyRecordName(const Array<uint8>& record) noexcept {
    uint32 length = 0;
    for (usize index = 0; index < CompileKeyLengthBytes; ++index) {
        length |= static_cast<uint32>(record[index]) << (8 * index);
    }

    return StringView(reinterpret_cast<const char*>(record.Data()) + CompileKeyLengthBytes, length);
}

// byte 사전 순서다(짧은 쪽이 앞 — 같은 앞부분이면).
int32 CompileKeyCompareBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    const usize shared = left.Size() < right.Size() ? left.Size() : right.Size();
    for (usize index = 0; index < shared; ++index) {
        if (left[index] != right[index]) {
            return left[index] < right[index] ? -1 : 1;
        }
    }

    if (left.Size() == right.Size()) {
        return 0;
    }

    return left.Size() < right.Size() ? -1 : 1;
}

Span<const uint8> CompileKeyTextBytes(StringView text) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount());
}

// 기록 목록이다. 이름 순(byName — 이름이 같으면 기록 byte 순) 또는 기록 byte 순으로 정렬해 수와
// 함께 쓴다. unique면 같은 기록은 하나만 쓴다.
struct CompileKeyRecords {
    CompileKeyRecords() noexcept
        : records(detail::PlumeCompilerAllocator()), order(detail::PlumeCompilerAllocator()) {
    }

    // 새 기록을 열어 writer를 돌려준다. 실패면 null이다.
    Array<uint8>* Open() noexcept {
        if (!records.TryPushBack(Array<uint8>(detail::PlumeCompilerAllocator()))) {
            return nullptr;
        }

        return &records[records.Size() - 1];
    }

    int32 Compare(uint32 left, uint32 right, bool byName) const noexcept {
        if (byName) {
            const int32 names =
                CompileKeyCompareBytes(CompileKeyTextBytes(CompileKeyRecordName(records[left])),
                                       CompileKeyTextBytes(CompileKeyRecordName(records[right])));
            if (names != 0) {
                return names;
            }
        }

        return CompileKeyCompareBytes(records[left].View(), records[right].View());
    }

    bool Write(CompileKeyWriter& writer, bool byName, bool unique) noexcept {
        order.Clear();
        for (uint32 index = 0; index < records.Size(); ++index) {
            if (!order.TryPushBack(index)) {
                return false;
            }
        }

        algo::Sort(Span<uint32>(order.Data(), order.Size()),
                   [this, byName](uint32 left, uint32 right) noexcept {
                       return Compare(left, right, byName) < 0;
                   });
        uint32 count = 0;
        for (usize index = 0; index < order.Size(); ++index) {
            const bool repeated =
                unique && index > 0 && Compare(order[index - 1], order[index], byName) == 0;
            count += repeated ? 0 : 1;
        }

        if (!writer.U32(count)) {
            return false;
        }

        for (usize index = 0; index < order.Size(); ++index) {
            const bool repeated =
                unique && index > 0 && Compare(order[index - 1], order[index], byName) == 0;
            if (!repeated && !writer.Raw(records[order[index]].View())) {
                return false;
            }
        }

        return true;
    }

    Array<Array<uint8>> records;
    Array<uint32> order;
};

// 읽는 컬렉션 namespace 하나와 그 찾기 답이다(found는 status가 Found일 때만 뜻이 있다).
struct CompileKeyCollection {
    uint32 status = CompileKeyCollectionMissing;
    PlumeResolvedCollection found;
};

// 키에 넣는 문서 하나다(의미 해시는 한 번만 계산한다).
struct CompileKeyDocument {
    const nodegraph::GraphDocument* document = nullptr;
    ContentHash hash;
};

// 키를 만드는 동안의 상태다.
class CompileKeyBuilder {
public:
    explicit CompileKeyBuilder(const PlumeSystemCompileRequest& request) noexcept
        : request_(request), documents_(detail::PlumeCompilerAllocator()),
          types_(detail::PlumeCompilerAllocator()),
          collectionSpaces_(detail::PlumeCompilerAllocator()),
          collections_(detail::PlumeCompilerAllocator()) {
    }

    Result<void> Write(Array<uint8>& out) noexcept {
        CompileKeyWriter writer(out);
        if (!writer.Text(CompileKeyMagic) || !writer.U32(PlumeCompilerVersion) ||
            !writer.U32(PlumeCompiledFormatVersion) || !writer.U32(PlumeVmFormatVersion) ||
            !writer.U32(PlumeCompileMessagesVersion) || !writer.U32(Flags()) ||
            !WriteEngineConstants(writer)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        // 문서 의미 해시·부른 스크립트·핀 타입을 먼저 모은다(타입 정의가 문서 앞에 온다).
        auto system = DocumentHash(request_.document);
        if (!system) {
            return Result<void>::Failure(system.Error());
        }

        for (const PlumeSystemCompileEmitter& emitter : request_.emitters) {
            if (emitter.enabled && emitter.document != nullptr) {
                if (auto hashed = DocumentHash(*emitter.document); !hashed) {
                    return Result<void>::Failure(hashed.Error());
                }
            }
        }

        if (auto walked = WalkDocuments(); !walked) {
            return walked;
        }

        if (auto resolved = ResolveCollections(); !resolved) {
            return resolved;
        }

        if (auto collected = CollectRequestTypes(); !collected) {
            return collected;
        }

        // 환경 테이블의 포트 class 테이블(09.8.9절 — 지금까지의 빈 외부 함수 표 자리)이다.
        if (auto ported = WritePortClasses(writer); !ported) {
            return ported;
        }

        if (auto typed = WriteTypes(writer); !typed) {
            return typed;
        }

        if (!writer.Hash(system.Value()) || !writer.Id(request_.spawnOutput) ||
            !writer.Id(request_.updateOutput) || !WriteEmitters(writer) ||
            !WriteUserParameters(writer) || !WriteStaticValues(writer) ||
            !WriteLiveConstants(writer) || !scripts_.Write(writer, false, true) ||
            !WriteCollections(writer)) {
            return Result<void>::Failure(failure_);
        }

        return Result<void>::Success();
    }

private:
    uint32 Flags() const noexcept {
        return (request_.optimize ? CompileKeyOptimizeBit : 0) |
               (request_.rapidIteration ? CompileKeyRapidIterationBit : 0) |
               (request_.trimAttributes ? CompileKeyTrimBit : 0) |
               (request_.trimAttributes && request_.ignoreParticleReadsForTrim
                    ? CompileKeyIgnoreParticleReadsBit
                    : 0) |
               (request_.compressAttributes ? CompileKeyCompressBit : 0);
    }

    static bool WriteEngineConstants(CompileKeyWriter& writer) noexcept {
        const Span<const PlumeEngineConstant> constants = PlumeEngineConstants();
        if (!writer.U32(static_cast<uint32>(constants.Size()))) {
            return false;
        }

        for (const PlumeEngineConstant& constant : constants) {
            if (!writer.Text(constant.name) || !writer.Text(constant.typeName)) {
                return false;
            }
        }

        return true;
    }

    // document의 의미 해시다(처음 보면 계산해 문서 목록에 더한다).
    Result<ContentHash> DocumentHash(const nodegraph::GraphDocument& document) noexcept {
        for (const CompileKeyDocument& known : documents_) {
            if (known.document == &document) {
                return Result<ContentHash>::Success(known.hash);
            }
        }

        auto hash = nodegraph::ComputeSemanticHash(document, request_.registry,
                                                   detail::PlumeCompilerAllocator());
        if (!hash) {
            return hash;
        }

        if (!documents_.TryPushBack(CompileKeyDocument{&document, hash.Value()})) {
            return Result<ContentHash>::Failure(ErrorCode::OutOfMemory);
        }

        return hash;
    }

    // 문서 목록을 차례로 돌며 핀 타입과 부른 스크립트를 모은다(부른 문서는 목록 끝에 더해진다).
    Result<void> WalkDocuments() noexcept {
        auto callType = request_.registry.Names().TryFind(PlumeNodeTypeName(PlumeNodeKind::Call));
        const Name call = callType ? callType.Value() : Name();
        for (usize index = 0; index < documents_.Size(); ++index) {
            const nodegraph::GraphDocument& document = *documents_[index].document;
            // 읽는 컬렉션 namespace(12.11.8절 — 태그 hook과 같은 모으기).
            if (auto reads = CollectPlumeCollectionReads(document, detail::PlumeCompilerAllocator(),
                                                         collectionSpaces_);
                !reads) {
                return reads;
            }

            for (const nodegraph::Graph& graph : document.graphs) {
                for (const nodegraph::GraphNode& node : graph.nodes) {
                    if (auto pins = CollectPinTypes(document, graph, node); !pins) {
                        return pins;
                    }

                    if (!call.IsNone() && node.type == call) {
                        if (auto called = AddCall(node); !called) {
                            return called;
                        }
                    }
                }
            }
        }

        return Result<void>::Success();
    }

    Result<void> CollectPinTypes(const nodegraph::GraphDocument& document,
                                 const nodegraph::Graph& graph,
                                 const nodegraph::GraphNode& node) noexcept {
        nodegraph::PinList pins(detail::PlumeCompilerAllocator());
        auto collected = request_.registry.CollectPins(document, graph, node, pins);
        if (!collected) {
            // 핀을 만들 수 없는 노드는 건너뛴다(의미 해시가 노드 byte를 담고 컴파일이 같은 오류를
            // 낸다).
            if (collected.Error() == ErrorCode::OutOfMemory) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            return Result<void>::Success();
        }

        for (const nodegraph::PinDescriptor& pin : pins.View()) {
            if (!AddType(PlumePinTypeOf(pin.type).type)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        return Result<void>::Success();
    }

    Result<void> AddCall(const nodegraph::GraphNode& node) noexcept {
        auto reader = nodegraph::NodePropertyReader::Open(
            detail::PlumeCompilerAllocator(), node.properties.bytes.View(),
            GeneratedType<PlumeCallNodeProperties>::Schema());
        auto script = reader ? reader.Value().ReadGuid("script", Guid{})
                             : Result<Guid>::Failure(reader.Error());
        auto version = reader ? reader.Value().ReadGuid("scriptVersion", Guid{})
                              : Result<Guid>::Failure(reader.Error());
        auto portType = reader ? reader.Value().ReadText("portType")
                               : Result<StringView>::Failure(reader.Error());
        if (!portType && portType.Error() == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        // 포트 함수 호출의 포트 타입은 연결이 없어도 포트 class 테이블에 든다(09.8.9절).
        if (portType && !portType.Value().IsEmpty()) {
            auto found = PlumeTypeRegistry::Find(portType.Value());
            if (found && PlumePortRegistry::Find(found.Value()) != nullptr &&
                !AddType(found.Value())) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        if (!script || !version) {
            // 속성을 읽을 수 없는 호출은 의미 해시가 담는다(할당 실패만 함수 실패).
            const bool outOfMemory = (!script && script.Error() == ErrorCode::OutOfMemory) ||
                                     (!version && version.Error() == ErrorCode::OutOfMemory);
            return outOfMemory ? Result<void>::Failure(ErrorCode::OutOfMemory)
                               : Result<void>::Success();
        }

        ContentHash hash;
        Span<const PlumeCompileVariable> variables;
        // 키는 해석기가 푼 판을 쓴다(09.8.9절 — 노출 판을 바꾸면 키가 바뀐다). 풀지 못하면 노드가
        // 요청한 판이다.
        Guid keyVersion = version.Value();
        // 폐기 표지·이유·추천은 ScriptDeprecated 문구를 바꾸므로 키에 든다(09.21.14절 PUD393).
        bool deprecated = false;
        StringView deprecationNote;
        StringView deprecationRecommendation;
        // 빈 script는 찾지 않는다: 포트 함수 호출은 script가 비어야 하고(9.8.5절), 모듈 호출의 빈
        // script는 번역기가 InvalidNodeProperties로 알린다. 찾으면 해석기가 헛경고를 낸다.
        if (request_.scripts != nullptr && script.Value() != Guid{}) {
            auto resolved =
                request_.scripts->ResolveScript(AssetId{script.Value()}, version.Value());
            if (!resolved && resolved.Error() == ErrorCode::OutOfMemory) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            // 판 없는 결과는 찾지 못한 것과 같다(번역기 OpenCallFrame과 같은 규칙 — 9.8.6절).
            if (resolved && resolved.Value().document != nullptr &&
                resolved.Value().version != Guid{}) {
                auto called = DocumentHash(*resolved.Value().document);
                if (!called) {
                    return Result<void>::Failure(called.Error());
                }

                hash = called.Value();
                variables = resolved.Value().variables;
                // 변수 binding 이름의 컬렉션 읽기(12.11.8절).
                if (auto bound = CollectBindingReads(variables); !bound) {
                    return bound;
                }

                keyVersion = resolved.Value().version;
                deprecated = resolved.Value().deprecated;
                deprecationNote = resolved.Value().deprecationNote;
                deprecationRecommendation = resolved.Value().deprecationRecommendation;
            }
        }

        Array<uint8>* record = scripts_.Open();
        if (record == nullptr) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        CompileKeyWriter writer(*record);
        if (!writer.Id(script.Value()) || !writer.Id(keyVersion) || !writer.Hash(hash) ||
            !WriteVariables(writer, variables) || !writer.Bool(deprecated) ||
            !writer.Text(deprecationNote) || !writer.Text(deprecationRecommendation)) {
            // 쓰기 실패는 할당 실패, 이름·타입 글을 얻지 못하면 NameText·TypeText가 정한 오류다.
            return Result<void>::Failure(failure_);
        }

        return Result<void>::Success();
    }

    // 부른 스크립트의 변수 기본값 모드다(차례 그대로 — 이름·타입·모드, Binding이면 binding 이름,
    // 06.12.16 PU4f2c1). 다른 모드의 binding은 컴파일이 보지 않으므로 넣지 않는다.
    bool WriteVariables(CompileKeyWriter& writer,
                        Span<const PlumeCompileVariable> variables) noexcept {
        if (!writer.U32(static_cast<uint32>(variables.Size()))) {
            return false;
        }

        for (const PlumeCompileVariable& variable : variables) {
            NameLease nameLease;
            StringView name;
            StringView type;
            if (!NameText(variable.name, nameLease, name) || !TypeText(variable.type, type) ||
                !writer.Text(name) || !writer.Text(type) ||
                !writer.U32(static_cast<uint32>(variable.mode)) || !AddType(variable.type)) {
                return false;
            }

            const bool bound =
                variable.mode == PlumeDefaultMode::Binding && !variable.binding.IsNone();
            if (!writer.Bool(bound)) {
                return false;
            }

            if (bound) {
                NameLease bindingLease;
                StringView binding;
                if (!NameText(variable.binding, bindingLease, binding) || !writer.Text(binding)) {
                    return false;
                }
            }
        }

        return true;
    }

    // Binding 모드 변수의 binding 이름에서 컬렉션 읽기를 모은다(12.11.8절).
    Result<void> CollectBindingReads(Span<const PlumeCompileVariable> variables) noexcept {
        for (const PlumeCompileVariable& variable : variables) {
            if (variable.mode != PlumeDefaultMode::Binding || variable.binding.IsNone()) {
                continue;
            }

            NameLease lease;
            StringView binding;
            if (!NameText(variable.binding, lease, binding)) {
                return Result<void>::Failure(failure_);
            }

            if (auto added = AddPlumeCollectionRead(binding, detail::PlumeCompilerAllocator(),
                                                    collectionSpaces_);
                !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    // 모은 namespace마다 찾기 답을 얻고(byte 순) 매개변수 타입을 타입 목록에 넣는다. 찾기가
    // null이면 모두 "없음"이다. 오류: 찾기의 OutOfMemory·할당 실패.
    Result<void> ResolveCollections() noexcept {
        SortPlumeCollectionReads(collectionSpaces_);
        for (const String& space : collectionSpaces_) {
            CompileKeyCollection answer;
            if (request_.collections != nullptr) {
                auto resolved = request_.collections->ResolveCollection(space.View());
                if (resolved) {
                    answer.status = CompileKeyCollectionFound;
                    answer.found = resolved.Value();
                } else if (resolved.Error() == ErrorCode::OutOfMemory) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                } else if (resolved.Error() == ErrorCode::NotFound) {
                    answer.status = CompileKeyCollectionMissing;
                } else if (resolved.Error() == ErrorCode::AlreadyExists) {
                    answer.status = CompileKeyCollectionAmbiguous;
                } else {
                    answer.status = CompileKeyCollectionInvalid;
                }
            }

            if (answer.status == CompileKeyCollectionFound) {
                for (const PlumeUserParameterDecl& parameter : answer.found.parameters) {
                    if (!AddType(parameter.type)) {
                        return Result<void>::Failure(ErrorCode::OutOfMemory);
                    }
                }
            }

            if (!collections_.TryPushBack(answer)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        return Result<void>::Success();
    }

    // 읽는 컬렉션이다: namespace(소문자, byte 순)마다 답 종류, 찾았으면 asset id·컬렉션 namespace
    // 글·매개변수 (이름, 타입) 목록(이름 byte 순). 값은 넣지 않는다(PUD529).
    bool WriteCollections(CompileKeyWriter& writer) noexcept {
        if (!writer.U32(static_cast<uint32>(collections_.Size()))) {
            return false;
        }

        for (usize index = 0; index < collections_.Size(); ++index) {
            const CompileKeyCollection& answer = collections_[index];
            if (!writer.Text(collectionSpaces_[index].View()) || !writer.U32(answer.status)) {
                return false;
            }

            if (answer.status != CompileKeyCollectionFound) {
                continue;
            }

            NameLease spaceLease;
            StringView space;
            if (!NameText(answer.found.collectionNamespace, spaceLease, space) ||
                !writer.Id(answer.found.asset.value) || !writer.Text(space)) {
                return false;
            }

            CompileKeyRecords records;
            for (const PlumeUserParameterDecl& parameter : answer.found.parameters) {
                Array<uint8>* record = records.Open();
                if (record == nullptr) {
                    return false;
                }

                CompileKeyWriter recordWriter(*record);
                NameLease lease;
                StringView name;
                StringView type;
                if (!NameText(parameter.name, lease, name) || !TypeText(parameter.type, type) ||
                    !recordWriter.Text(name) || !recordWriter.Text(type)) {
                    return false;
                }
            }

            if (!records.Write(writer, true, false)) {
                return false;
            }
        }

        return true;
    }

    bool AddType(PlumeTypeId type) noexcept {
        if (!type.IsValid()) {
            return true;
        }

        for (const PlumeTypeId known : types_) {
            if (known == type) {
                return true;
            }
        }

        return static_cast<bool>(types_.TryPushBack(type));
    }

    // User 매개변수·즉시 상수 값의 타입과 struct 성분 타입(재귀 — 목록 끝까지 돈다)이다.
    Result<void> CollectRequestTypes() noexcept {
        for (const PlumeUserParameterDecl& user : request_.userParameters) {
            if (!AddType(user.type)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        // rapidIteration이면 값이 키에 없으므로 값의 타입도 넣지 않는다(값 목록만 바뀐 요청이 같은
        // 키여야 캐시 원소를 다시 쓴다 — 06.12.11 PU4e4b).
        if (!request_.rapidIteration) {
            for (const PlumeCompileConstant& constant : request_.rapidIterationValues) {
                if (!AddType(constant.type)) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }
            }
        }

        for (usize index = 0; index < types_.Size(); ++index) {
            for (const PlumeStructMember& member :
                 PlumeTypeRegistry::StructMembers(types_[index])) {
                if (!AddType(member.type)) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }
            }
        }

        return Result<void>::Success();
    }

    static bool WriteOffsets(CompileKeyWriter& writer, Span<const uint16> offsets) noexcept {
        if (!writer.U32(static_cast<uint32>(offsets.Size()))) {
            return false;
        }

        for (const uint16 offset : offsets) {
            if (!writer.U32(offset)) {
                return false;
            }
        }

        return true;
    }

    bool WriteType(CompileKeyWriter& writer, PlumeTypeId type) noexcept {
        StringView name;
        if (!TypeText(type, name)) {
            return false;
        }

        const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(type);
        if (layout == nullptr) {
            return writer.Text(name);
        }

        if (!writer.Text(name) || !writer.U32(static_cast<uint32>(layout->typeClass)) ||
            !writer.U32(layout->valueBytes) || !writer.U32(layout->valueAlignment) ||
            !WriteOffsets(writer, layout->floatOffsets) ||
            !WriteOffsets(writer, layout->int32Offsets) ||
            !WriteOffsets(writer, layout->halfOffsets)) {
            return false;
        }

        const Span<const PlumeEnumValue> values = PlumeTypeRegistry::EnumValues(type);
        if (!writer.U32(static_cast<uint32>(values.Size()))) {
            return false;
        }

        for (const PlumeEnumValue& value : values) {
            if (!writer.Text(value.name) || !writer.I32(value.value) ||
                !writer.Bool(value.hidden)) {
                return false;
            }
        }

        const Span<const PlumeStructMember> members = PlumeTypeRegistry::StructMembers(type);
        if (!writer.U32(static_cast<uint32>(members.Size()))) {
            return false;
        }

        for (const PlumeStructMember& member : members) {
            StringView memberType;
            if (!TypeText(member.type, memberType) || !writer.Text(member.name) ||
                !writer.Text(memberType)) {
                return false;
            }
        }

        // clearEachFrame은 갱신 입력 읽기를 바꾸므로 타입 정의에 든다(06.12.23절 PUD124).
        return writer.Bool(PlumeTypeRegistry::ClearsEachFrame(type));
    }

    // 포트 함수 서술 하나다(설명 글·갱신 함수는 결과를 바꾸지 않아 넣지 않는다).
    static bool WritePortFunction(CompileKeyWriter& writer,
                                  const PlumePortFunction& function) noexcept {
        if (!writer.Text(function.name) || !writer.U32(function.version) ||
            !writer.U32(static_cast<uint32>(function.targets)) || !writer.U32(function.roles) ||
            !writer.U32(static_cast<uint32>(function.flags)) ||
            !writer.U32(static_cast<uint32>(function.inputs.Size()))) {
            return false;
        }

        for (const PlumePortArgument& input : function.inputs) {
            if (!writer.Text(input.name) || !writer.Text(input.type) ||
                !writer.U32(static_cast<uint32>(input.defaultFloats.Size()))) {
                return false;
            }

            for (const float value : input.defaultFloats) {
                if (!writer.U32(platform::BitCast<uint32>(value))) {
                    return false;
                }
            }

            if (!writer.U32(static_cast<uint32>(input.defaultInts.Size()))) {
                return false;
            }

            for (const int32 value : input.defaultInts) {
                if (!writer.I32(value)) {
                    return false;
                }
            }
        }

        if (!writer.U32(static_cast<uint32>(function.outputs.Size()))) {
            return false;
        }

        for (const PlumePortArgument& output : function.outputs) {
            if (!writer.Text(output.name) || !writer.Text(output.type)) {
                return false;
            }
        }

        if (!writer.U32(static_cast<uint32>(function.specifiers.Size()))) {
            return false;
        }

        for (const PlumePortSpecifier& specifier : function.specifiers) {
            if (!writer.Text(specifier.key) || !writer.Text(specifier.defaultValue)) {
                return false;
            }
        }

        return true;
    }

    // 포트 GPU 서술이다(08.28-Pu9g1PortGpuFunctions.ko.md 8.28.2절 7항 — include·word 수·HLSL
    // 이름이 GPU kernel 원문을 바꾼다).
    static bool WritePortGpu(CompileKeyWriter& writer, const PlumePortGpuDesc* gpu) noexcept {
        if (!writer.Bool(gpu != nullptr)) {
            return false;
        }

        if (gpu == nullptr) {
            return true;
        }

        if (!writer.Text(gpu->include) || !writer.U32(gpu->words) ||
            !writer.U32(static_cast<uint32>(gpu->functions.Size()))) {
            return false;
        }

        for (const PlumePortGpuFunction& function : gpu->functions) {
            if (!writer.Text(function.name) || !writer.Text(function.hlsl)) {
                return false;
            }
        }

        return true;
    }

    // 포트 class 테이블이다(09.8.9절 — 모은 타입 가운데 포트 타입, 타입 이름 순). 포트 타입 번호는
    // 프로세스마다 달라 넣지 않는다.
    Result<void> WritePortClasses(CompileKeyWriter& writer) noexcept {
        CompileKeyRecords records;
        for (const PlumeTypeId type : types_) {
            const PlumePortClassDesc* described = PlumePortRegistry::Find(type);
            if (described == nullptr) {
                continue;
            }

            StringView name;
            if (!TypeText(type, name)) {
                return Result<void>::Failure(failure_);
            }

            Array<uint8>* record = records.Open();
            if (record == nullptr) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            CompileKeyWriter classWriter(*record);
            if (!classWriter.Text(name) || !classWriter.Text(described->memberPinName) ||
                !classWriter.U32(static_cast<uint32>(described->targets)) ||
                !classWriter.U32(static_cast<uint32>(described->classFlags)) ||
                !classWriter.U32(static_cast<uint32>(described->functions.Size()))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            for (const PlumePortFunction& function : described->functions) {
                if (!WritePortFunction(classWriter, function)) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }
            }

            if (!WritePortGpu(classWriter, described->gpu)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        if (!records.Write(writer, true, true)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        return Result<void>::Success();
    }

    Result<void> WriteTypes(CompileKeyWriter& writer) noexcept {
        CompileKeyRecords records;
        for (const PlumeTypeId type : types_) {
            Array<uint8>* record = records.Open();
            if (record == nullptr) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            CompileKeyWriter typeWriter(*record);
            if (!WriteType(typeWriter, type)) {
                return Result<void>::Failure(failure_);
            }
        }

        if (!records.Write(writer, true, true)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        return Result<void>::Success();
    }

    // 이름 목록(Name)을 이름 순으로 쓴다.
    bool WriteNames(CompileKeyWriter& writer, Span<const Name> names) noexcept {
        CompileKeyRecords records;
        for (const Name name : names) {
            Array<uint8>* record = records.Open();
            NameLease lease;
            StringView text;
            if (record == nullptr || !NameText(name, lease, text) ||
                !CompileKeyWriter(*record).Text(text)) {
                return false;
            }
        }

        return records.Write(writer, true, false);
    }

    // 이름 글이다. 얻지 못하면(요청 pool의 이름이 아님) 키를 InvalidArgument로 실패시킨다 — 빈 글을
    // 쓰면 다른 입력이 같은 키가 된다.
    bool NameText(Name name, NameLease& lease, StringView& out) noexcept {
        auto acquired = request_.registry.Names().Acquire(name);
        if (!acquired) {
            failure_ = acquired.Error() == ErrorCode::OutOfMemory ? ErrorCode::OutOfMemory
                                                                  : ErrorCode::InvalidArgument;
            return false;
        }

        lease = Move(acquired.Value());
        out = lease.View();
        return true;
    }

    // 타입 등록표 이름이다. 모르는 타입이면 키를 InvalidArgument로 실패시킨다.
    bool TypeText(PlumeTypeId type, StringView& out) noexcept {
        out = PlumeTypeRegistry::Name(type);
        if (out.IsEmpty()) {
            failure_ = ErrorCode::InvalidArgument;
            return false;
        }

        return true;
    }

    // 처리기(요청 차례 — 차례가 처리기 스크립트 차례다)와 emitterDependencies(요청 차례 — 의존 순회
    // 차례가 순환 처리 결과를 바꾼다)다(08.21.2절). 생성 수 필드도 결과 형식에 실리므로 넣는다.
    bool WriteEventHandlers(CompileKeyWriter& writer,
                            const PlumeSystemCompileEmitter& emitter) noexcept {
        if (!writer.U32(static_cast<uint32>(emitter.eventHandlers.Size()))) {
            return false;
        }

        for (const PlumeSystemCompileEventHandler& handler : emitter.eventHandlers) {
            NameLease lease;
            StringView eventName;
            const bool named = !handler.sourceEventName.IsNone();
            if ((named && !NameText(handler.sourceEventName, lease, eventName)) ||
                !writer.Id(handler.id) || !writer.Id(handler.output) ||
                !writer.U32(static_cast<uint32>(handler.mode)) ||
                !writer.Bool(handler.updateInitialValues) || !writer.Id(handler.sourceEmitterId) ||
                !writer.Bool(named) || !writer.Text(eventName) ||
                !writer.I32(handler.spawnNumber) || !writer.I32(handler.maxEventsPerFrame) ||
                !writer.Bool(handler.randomSpawnNumber) || !writer.I32(handler.minSpawnNumber)) {
                return false;
            }
        }

        if (!writer.U32(static_cast<uint32>(emitter.emitterDependencies.Size()))) {
            return false;
        }

        for (const Guid& dependency : emitter.emitterDependencies) {
            if (!writer.Id(dependency)) {
                return false;
            }
        }

        return true;
    }

    // 이름(None이면 빈 글과 거짓 표지)이다.
    bool WriteOptionalName(CompileKeyWriter& writer, Name name) noexcept {
        NameLease lease;
        StringView text;
        const bool named = !name.IsNone();
        return (!named || NameText(name, lease, text)) && writer.Bool(named) && writer.Text(text);
    }

    static bool WriteAttributeBinding(CompileKeyWriter& writer,
                                      const PlumeAttributeBinding& binding) noexcept {
        return writer.Text(binding.rootName.View()) && writer.Text(binding.type.View()) &&
               writer.U32(static_cast<uint32>(binding.source));
    }

    static bool WriteValueBinding(CompileKeyWriter& writer,
                                  const PlumeParameterBindingWithValue& binding) noexcept {
        return writer.Text(binding.binding.name.View()) &&
               writer.Text(binding.binding.type.View()) && writer.Bytes(binding.value.View());
    }

    // 시뮬레이션 단계(요청 차례 — 차례가 단계 실행 차례다)와 묶음 반복이다(08.32.3절). 꺼진 단계는
    // 표지와 id만 쓴다(그 값은 결과에 닿지 않는다). 꺼진 묶음도 같다.
    bool WriteSimStages(CompileKeyWriter& writer,
                        const PlumeSystemCompileEmitter& emitter) noexcept {
        if (!writer.U32(static_cast<uint32>(emitter.simStages.Size()))) {
            return false;
        }

        for (const PlumeSystemCompileSimStage& entry : emitter.simStages) {
            const PlumeSimulationStage* stage = entry.stage;
            if (!writer.Id(entry.output) || !writer.Bool(stage != nullptr)) {
                return false;
            }

            if (stage == nullptr) {
                continue;
            }

            if (!writer.Bool(stage->enabled) || !writer.Id(stage->id)) {
                return false;
            }

            if (!stage->enabled) {
                continue;
            }

            if (!WriteOptionalName(writer, stage->name) ||
                !writer.Text(stage->enabledBinding.name.View()) ||
                !writer.Text(stage->enabledBinding.type.View()) ||
                !writer.U32(static_cast<uint32>(stage->iterationSource)) ||
                !WriteValueBinding(writer, stage->numIterations) ||
                !writer.U32(static_cast<uint32>(stage->executeBehavior)) ||
                !writer.Bool(stage->disablePartialParticleUpdate) ||
                !writer.Text(stage->dataPort.View()) ||
                !writer.Bool(stage->particleIterationStateEnabled) ||
                !WriteAttributeBinding(writer, stage->particleIterationStateBinding) ||
                !writer.I32(stage->particleIterationStateRange.x) ||
                !writer.I32(stage->particleIterationStateRange.y) ||
                !writer.Bool(stage->gpuDispatchForceLinear) ||
                !writer.Bool(stage->overrideGpuDispatchNumThreads) ||
                !WriteValueBinding(writer, stage->overrideGpuDispatchNumThreadsX) ||
                !WriteValueBinding(writer, stage->overrideGpuDispatchNumThreadsY) ||
                !WriteValueBinding(writer, stage->overrideGpuDispatchNumThreadsZ) ||
                !writer.U32(static_cast<uint32>(stage->directDispatchType)) ||
                !writer.U32(static_cast<uint32>(stage->directDispatchElementType)) ||
                !WriteValueBinding(writer, stage->elementCountX) ||
                !WriteValueBinding(writer, stage->elementCountY) ||
                !WriteValueBinding(writer, stage->elementCountZ)) {
                return false;
            }
        }

        if (!writer.U32(static_cast<uint32>(emitter.simStageLoops.Size()))) {
            return false;
        }

        for (const PlumeSimStageLoop& loop : emitter.simStageLoops) {
            if (!writer.Bool(loop.enabled)) {
                return false;
            }

            if (loop.enabled &&
                (!WriteOptionalName(writer, loop.numLoopsBinding) || !writer.I32(loop.numLoops) ||
                 !WriteOptionalName(writer, loop.stageNameStart) ||
                 !WriteOptionalName(writer, loop.stageNameEnd))) {
                return false;
            }
        }

        return true;
    }

    bool WriteEmitters(CompileKeyWriter& writer) noexcept {
        if (!writer.U32(static_cast<uint32>(request_.emitters.Size()))) {
            return false;
        }

        for (const PlumeSystemCompileEmitter& emitter : request_.emitters) {
            if (!writer.Id(emitter.id) || !writer.Text(emitter.name) ||
                !writer.Bool(emitter.enabled)) {
                return false;
            }

            if (!emitter.enabled) {
                continue;
            }

            bool written = false;
            if (emitter.document == nullptr) {
                written = writer.U32(CompileKeyDocumentMissing) && writer.Hash(ContentHash{});
            } else {
                for (const CompileKeyDocument& known : documents_) {
                    if (known.document == emitter.document) {
                        written = writer.U32(CompileKeyDocumentPresent) && writer.Hash(known.hash);
                        break;
                    }
                }
            }

            if (!written || !writer.Id(emitter.emitterSpawnOutput) ||
                !writer.Id(emitter.emitterUpdateOutput) ||
                !writer.Id(emitter.particleSpawnOutput) ||
                !writer.Id(emitter.particleUpdateOutput) ||
                !writer.U32(static_cast<uint32>(emitter.simTarget)) ||
                !writer.Bool(emitter.persistentIds) ||
                !writer.U32(static_cast<uint32>(emitter.interpolatedSpawn)) ||
                !writer.Bool(emitter.localSpace) || !writer.Bool(emitter.determinism) ||
                !WriteEventHandlers(writer, emitter) || !WriteSimStages(writer, emitter) ||
                !WriteNames(writer, emitter.rendererPreviousAttributes)) {
                return false;
            }

            if (request_.trimAttributes && (!WriteNames(writer, emitter.attributesToPreserve) ||
                                            !WriteNames(writer, emitter.rendererAttributes))) {
                return false;
            }

            // 포트 읽기 칸은 다듬기를 볼 때만 결과를 바꾼다(9.16.6절 — 마커 값 16과 같은 규칙).
            if (request_.trimAttributes && !request_.ignoreParticleReadsForTrim &&
                !writer.Bool(emitter.attributesReadByPorts)) {
                return false;
            }
        }

        return true;
    }

    bool WriteUserParameters(CompileKeyWriter& writer) noexcept {
        CompileKeyRecords records;
        for (const PlumeUserParameterDecl& user : request_.userParameters) {
            Array<uint8>* record = records.Open();
            NameLease lease;
            if (record == nullptr) {
                return false;
            }

            CompileKeyWriter recordWriter(*record);
            StringView name;
            StringView type;
            if (!NameText(user.name, lease, name) || !TypeText(user.type, type) ||
                !recordWriter.Text(name) || !recordWriter.Text(type)) {
                return false;
            }
        }

        return records.Write(writer, true, false);
    }

    bool WriteStaticValues(CompileKeyWriter& writer) noexcept {
        CompileKeyRecords records;
        for (const PlumeStaticValue& value : request_.staticValues) {
            Array<uint8>* record = records.Open();
            NameLease lease;
            if (record == nullptr) {
                return false;
            }

            CompileKeyWriter recordWriter(*record);
            StringView name;
            if (!NameText(value.name, lease, name) || !recordWriter.Text(name) ||
                !recordWriter.I32(value.value)) {
                return false;
            }
        }

        return records.Write(writer, true, false);
    }

    // 굽기 때만 값을 넣는다(uniform 때는 값이 키에 없다 — 값만 바꾸면 재컴파일하지 않는다).
    bool WriteLiveConstants(CompileKeyWriter& writer) noexcept {
        CompileKeyRecords records;
        if (!request_.rapidIteration) {
            for (const PlumeCompileConstant& constant : request_.rapidIterationValues) {
                Array<uint8>* record = records.Open();
                if (record == nullptr) {
                    return false;
                }

                CompileKeyWriter recordWriter(*record);
                StringView type;
                if (!TypeText(constant.type, type) || !recordWriter.Text(constant.name) ||
                    !recordWriter.Text(type) || !recordWriter.Bytes(constant.value)) {
                    return false;
                }
            }
        }

        return records.Write(writer, true, false);
    }

    const PlumeSystemCompileRequest& request_;
    // 쓰기가 거짓을 돌려줄 때의 오류다(할당 실패, 이름·타입 글 실패는 InvalidArgument).
    ErrorCode failure_ = ErrorCode::OutOfMemory;
    Array<CompileKeyDocument> documents_;
    Array<PlumeTypeId> types_;
    CompileKeyRecords scripts_;
    // 읽는 컬렉션 namespace(소문자)와 같은 차례의 찾기 답이다.
    Array<String> collectionSpaces_;
    Array<CompileKeyCollection> collections_;
};

} // namespace

namespace plume_compiler_detail {

Result<void> WritePlumeSystemCompileKeyBytes(const PlumeSystemCompileRequest& request,
                                             Array<uint8>& out) noexcept {
    out.Clear();
    CompileKeyBuilder builder(request);
    if (auto written = builder.Write(out); !written) {
        out.Clear();
        return written;
    }

    return Result<void>::Success();
}

} // namespace plume_compiler_detail

Result<ContentHash>
ComputePlumeSystemCompileKey(const PlumeSystemCompileRequest& request) noexcept {
    Array<uint8> bytes(detail::PlumeCompilerAllocator());
    if (auto written = plume_compiler_detail::WritePlumeSystemCompileKeyBytes(request, bytes);
        !written) {
        return Result<ContentHash>::Failure(written.Error());
    }

    return Result<ContentHash>::Success(ContentHasher::Hash(bytes.View()));
}

} // namespace rocks
