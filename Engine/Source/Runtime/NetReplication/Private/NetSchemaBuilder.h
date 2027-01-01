#pragma once

#include <NetReplication/NetSchema.h>

namespace rocks::net {

// 값 모양의 나무를 검사해 NetSchema의 필드 표와 노드를 채운다.
class NetSchemaBuilder {
public:
    NetSchemaBuilder(NetSchema& schema, NetSchemaFailure& failure) noexcept
        : schema_(schema), failure_(failure) {
    }

    Result<void> Build(const NetSchemaSource& source) noexcept;

private:
    struct FieldInput {
        const NetValueShape& shape;
        const FieldNetMeta& meta;      // 조건·그룹·Predicted를 가진 필드 지정자
        const FieldNetMeta& valueMeta; // 값을 줄이는 지정자
        uint32 source = 0;
        void* (*memberAddress)(void*) noexcept = nullptr;
    };

    Result<void> Fail(ErrorCode error, const char* reason) noexcept;
    // 원소 단위로 보내지 않는 컨테이너가 상한을 넘는지다.
    Result<void> CheckContainer(uint64 maxBits, bool holdsText) noexcept;
    Result<void> AddSourceField(const NetValueShape& shape, uint32 source) noexcept;
    Result<void> AddField(const FieldInput& input) noexcept;
    // NetDelta 필드의 바로 아래 멤버를 단위로 묶는다(7.72절).
    Result<void> AddUnits(NetSchemaField& field) noexcept;
    Result<uint8> FindOrAddGroup(StringView name) noexcept;

    // nodes_[index]를 채운다. 자식은 배열 끝에 이어 붙이므로 노드 참조를 들고 있지 않는다.
    Result<void> BuildNode(uint32 index, const NetValueShape& shape, const FieldNetMeta& meta,
                           bool predicted, uint32 depth) noexcept;
    Result<void> BuildInteger(NetValueNode& node, const FieldNetMeta& meta) noexcept;
    Result<void> BuildEnumeration(NetValueNode& node) noexcept;
    // 선언한 값을 작은 것부터, 겹치지 않게 늘어놓은 표다. schema가 갖는다.
    Result<Span<const int64>> ListChoices(const EnumSchema& schema) noexcept;
    Result<void> BuildReal(NetValueNode& node, const FieldNetMeta& meta, bool predicted) noexcept;
    Result<void> BuildStruct(uint32 index, const NetValueShape& shape, const FieldNetMeta& meta,
                             bool predicted, uint32 depth) noexcept;
    Result<void> BuildContainer(uint32 index, const NetValueShape& shape, const FieldNetMeta& meta,
                                bool predicted, uint32 depth) noexcept;
    Result<void> AddChildren(uint32 index, usize count) noexcept;

    NetSchema& schema_;
    NetSchemaFailure& failure_;
    bool numberedObjects_ = false;
    bool arguments_ = false;
    uint32 plainDeltas_ = 0;
};

} // namespace rocks::net
