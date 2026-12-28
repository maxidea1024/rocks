#pragma once

#include <Base/Types.h>
#include <ControlRig/RegisteredRigNode.h>
#include <ControlRig/RigNodePinList.h>
#include <ControlRig/RigNodeType.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <NodeGraph/NodePropertyReader.h>

namespace rocks {

// rig 그래프의 노드 종류 등록표다(Docs/Design/ControlRig 3.3절). 프로그램의 로드와 도구가 이 표
// 하나를 읽는다.
//
// 게임 모듈은 시작할 때 EngineRigNodes()에 노드를 등록하고, 내릴 때 해제한다. 그 노드를 쓰는
// 프로그램이 남아 있으면 프로그램이 쥔 lease가 모듈을 붙잡는다.
//
// 스레드: 등록, 해제, 조회는 게임 스레드에서 한다. 쿠킹 중에는 등록을 바꾸지 않으므로 쿠킹 작업은
// 여러 스레드에서 조회해도 된다.
class ROCKS_CONTROLRIG_API RigNodeRegistry {
public:
    // 키의 길이 상한(byte)이다.
    static constexpr usize MaxKeyBytes = 128;
    // 설정과 상태의 크기의 상한이다. 정렬의 상한은 MaxRigValueAlignment다.
    static constexpr uint32 MaxNodeDataBytes = 1048576;

    explicit RigNodeRegistry(Allocator& allocator) noexcept : nodes_(allocator) {
    }

    RigNodeRegistry(const RigNodeRegistry&) = delete;
    RigNodeRegistry& operator=(const RigNodeRegistry&) = delete;

    // 노드를 등록한다. 돌려준 번호로 해제한다.
    //
    // 오류: 서술이 규칙에 맞지 않음 InvalidArgument(키의 글자와 길이, 버전 0, 1보다 큰 버전인데
    // migrate가 없음, displayName이 비었음, 핀의 key가 비었거나 겹침, 기본값을 읽을 수 없음, 종류에
    // 맞지 않는 핀이나 함수, Any 핀과 anyTypes가 어긋남, 설정의 크기와 함수가 어긋남, 정렬이나
    // 크기가 상한을 넘음, 문서에 보이는 핀이 너무 많음), 같은 키가 이미 있음(대소문자 무시)
    // AlreadyExists, 할당 실패. 실패하면 표는 그대로다.
    Result<uint64> Register(const RigNodeType& type, ModuleLease lease) noexcept;

    // 등록을 푼다. 오류: 없는 번호 NotFound.
    Result<void> Unregister(uint64 id) noexcept;

    // 키가 같은 노드다(대소문자 구별). 없으면 nullptr이다. 다음 등록이나 해제까지 유효하다.
    const RegisteredRigNode* Find(StringView key) const noexcept;

    // 등록한 순서다. 다음 등록이나 해제까지 유효하다.
    Span<const RegisteredRigNode> Nodes() const noexcept {
        return nodes_.View();
    }

    // 등록이나 해제가 성공할 때마다 오른다. 표에서 만든 것을 다시 만들어야 하는지 알 때 쓴다.
    uint64 Revision() const noexcept {
        return revision_;
    }

private:
    friend ROCKS_CONTROLRIG_API Result<void>
    RegisterBuiltInRigNodes(RigNodeRegistry& registry) noexcept;

    Array<RegisteredRigNode> nodes_;
    uint64 nextId_ = 1;
    uint64 revision_ = 0;
};

// 엔진의 노드를 모두 등록한다(Docs/Design/ControlRig 9·10장). 이미 있는 키는 그대로 두고
// 없는 것만 더한다. 시험과 도구가 자기 등록표에 부른다. 오류: 할당 실패, 대소문자만 다른 키가
// 있으면 AlreadyExists. 그때 등록된 노드는 부르기 전과 같다.
ROCKS_CONTROLRIG_API Result<void> RegisterBuiltInRigNodes(RigNodeRegistry& registry) noexcept;

// 프로세스가 함께 쓰는 등록표다. 엔진의 노드가 들어 있다. 게임 모듈의 시작 함수와 쿠킹 도구가 엔진
// 객체 없이 쓴다.
ROCKS_CONTROLRIG_API RigNodeRegistry& EngineRigNodes() noexcept;

// 속성 Record를 연다. 지금 버전만 받는다. 버전이 다르면 Unsupported다. bytes가 비어 있으면 모두
// 기본값이다. type.properties가 있어야 한다.
ROCKS_CONTROLRIG_API Result<nodegraph::NodePropertyReader>
OpenRigNodeProperties(const RigNodeType& type, Span<const uint8> bytes,
                      Allocator& allocator) noexcept;

// 위와 같다. 등록표에 없는 노드의 속성을 도구가 읽을 때 쓴다.
ROCKS_CONTROLRIG_API Result<nodegraph::NodePropertyReader>
OpenRigNodeProperties(const TypeSchema& schema, Span<const uint8> bytes,
                      Allocator& allocator) noexcept;

// type의 핀을 모두 모은다: 고정 핀, 그 뒤에 propertyBytes(속성 Record, 비어 있으면 모두 기본값)에서
// 나온 핀이다. pins는 먼저 비운다.
//
// 오류: 속성을 읽지 못하면 그 오류, 핀이 규칙에 맞지 않으면 InvalidArgument, 할당 실패.
ROCKS_CONTROLRIG_API Result<void> CollectRigNodePins(const RigNodeType& type,
                                                     Span<const uint8> propertyBytes,
                                                     Allocator& allocator,
                                                     RigNodePinList& pins) noexcept;

} // namespace rocks
