/*
 *  Copyright 2023-2026 Diligent Graphics LLC
 *
 *  Licensed under the Apache License, Version 2.0 (the "License");
 *  you may not use this file except in compliance with the License.
 *  You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 *  Unless required by applicable law or agreed to in writing, software
 *  distributed under the License is distributed on an "AS IS" BASIS,
 *  WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *  See the License for the specific language governing permissions and
 *  limitations under the License.
 *
 *  In no event and under no legal theory, whether in tort (including negligence),
 *  contract, or otherwise, unless required by applicable law (such as deliberate
 *  and grossly negligent acts) or agreed to in writing, shall any Contributor be
 *  liable for any damages, including any direct, indirect, special, incidental,
 *  or consequential damages of any character arising as a result of this License or
 *  out of the use or inability to use the software (including but not limited to damages
 *  for loss of goodwill, work stoppage, computer failure or malfunction, or any and
 *  all other commercial damages or losses), even if such Contributor has been advised
 *  of the possibility of such damages.
 */

#include "pch.h"

#include <utility>

#include "QueryManagerWebGPU.hpp"
#include "WebGPUTypeConversions.hpp"

namespace Diligent
{

QueryManagerWebGPU::QueryManagerWebGPU(RenderDeviceWebGPUImpl* pRenderDeviceWebGPU, const Uint32 QueryHeapSizes[])
{
    const RenderDeviceInfo& DevInfo = pRenderDeviceWebGPU->GetDeviceInfo();

    // clang-format off
    static_assert(QUERY_TYPE_OCCLUSION           == 1, "Unexpected value of QUERY_TYPE_OCCLUSION. EngineWebGPUCreateInfo::QueryPoolSizes must be updated");
    static_assert(QUERY_TYPE_BINARY_OCCLUSION    == 2, "Unexpected value of QUERY_TYPE_BINARY_OCCLUSION. EngineWebGPUCreateInfo::QueryPoolSizes must be updated");
    static_assert(QUERY_TYPE_TIMESTAMP           == 3, "Unexpected value of QUERY_TYPE_TIMESTAMP. EngineWebGPUCreateInfo::QueryPoolSizes must be updated");
    static_assert(QUERY_TYPE_PIPELINE_STATISTICS == 4, "Unexpected value of QUERY_TYPE_PIPELINE_STATISTICS. EngineWebGPUCreateInfo::QueryPoolSizes must be updated");
    static_assert(QUERY_TYPE_DURATION            == 5, "Unexpected value of QUERY_TYPE_DURATION. EngineWebGPUCreateInfo::QueryPoolSizes must be updated");
    static_assert(QUERY_TYPE_NUM_TYPES           == 6, "Unexpected value of QUERY_TYPE_NUM_TYPES. EngineWebGPUCreateInfo::QueryPoolSizes must be updated");
    // clang-format on

    if (DevInfo.Features.OcclusionQueries)
    {
        m_QuerySets[QUERY_TYPE_OCCLUSION] = MakeNewRCObj<QuerySetObject>()(pRenderDeviceWebGPU, QueryHeapSizes[QUERY_TYPE_OCCLUSION], QUERY_TYPE_OCCLUSION);
    }

    // WebGPU accepts a single timestamp set per pass. Share it between both
    // query types and reserve two extra slots for the current pass.
    if (DevInfo.Features.TimestampQueries || DevInfo.Features.DurationQueries)
    {
        constexpr Uint32 MaxQueryCount  = 4096; // WebGPU limit per query set.
        const Uint64     TimestampCount = DevInfo.Features.TimestampQueries ? QueryHeapSizes[QUERY_TYPE_TIMESTAMP] : 0;
        const Uint64     DurationCount  = DevInfo.Features.DurationQueries ? QueryHeapSizes[QUERY_TYPE_DURATION] : 0;
        const Uint32     Count          = static_cast<Uint32>(std::min<Uint64>(TimestampCount + 2 * DurationCount + 2, MaxQueryCount));

        m_QuerySets[QUERY_TYPE_TIMESTAMP] = MakeNewRCObj<QuerySetObject>()(pRenderDeviceWebGPU, Count, QUERY_TYPE_TIMESTAMP);
        m_Timestamps.resize(Count);
    }
}

QueryManagerWebGPU::~QueryManagerWebGPU()
{
    ReleasePassTimestamps();
    std::stringstream QueryUsageSS;
    QueryUsageSS << "WebGPU query manager peak usage:";
    for (Uint32 QueryType = QUERY_TYPE_UNDEFINED + 1; QueryType < QUERY_TYPE_NUM_TYPES; ++QueryType)
    {
        auto& pQuerySetObject = m_QuerySets[QueryType];
        if (!pQuerySetObject)
            continue;

        QueryUsageSS << std::endl
                     << std::setw(30) << std::left << GetQueryTypeString(static_cast<QUERY_TYPE>(QueryType)) << ": "
                     << std::setw(4) << std::right << pQuerySetObject->GetMaxAllocatedQueries()
                     << '/' << std::setw(4) << pQuerySetObject->GetQueryCount();
    }
    LOG_INFO_MESSAGE(QueryUsageSS.str());
}

Uint32 QueryManagerWebGPU::AllocateQuery(QUERY_TYPE Type)
{
    const Uint32 Index = m_QuerySets[Type]->Allocate();
    if (Index == InvalidIndex)
    {
        LOG_ERROR_MESSAGE("Failed to allocate WebGPU query for type ", GetQueryTypeString(Type),
                          ". Increase the query pool size in EngineWebGPUCreateInfo.");
    }
    else if (Type == QUERY_TYPE_TIMESTAMP)
    {
        m_Timestamps[Index] = {1, false};
    }
    return Index;
}

void QueryManagerWebGPU::DiscardQuery(QUERY_TYPE Type, Uint32 Index)
{
    if (Index == InvalidIndex)
        return;
    if (Type == QUERY_TYPE_TIMESTAMP)
    {
        VERIFY_EXPR(m_Timestamps[Index].RefCount > 0);
        if (--m_Timestamps[Index].RefCount != 0)
            return;
    }
    m_QuerySets[Type]->Discard(Index);
}

void QueryManagerWebGPU::ReleasePassTimestamps()
{
    if (m_PassTimestamps.querySet)
    {
        DiscardQuery(QUERY_TYPE_TIMESTAMP, m_PassTimestamps.beginningOfPassWriteIndex);
        DiscardQuery(QUERY_TYPE_TIMESTAMP, m_PassTimestamps.endOfPassWriteIndex);
        m_PassTimestamps = {};
    }
    DiscardQuery(QUERY_TYPE_TIMESTAMP, m_NextPassStart);
    m_NextPassStart = InvalidIndex;
}

const WGPUPassTimestampWrites* QueryManagerWebGPU::BeginPass()
{
    m_AnyPassStarted = true;

    // Queries can be issued after the pass starts, when it is too late to
    // change the descriptor. Sample while any time query objects exist.
    if (m_NumTimeQueries.load(std::memory_order_relaxed) == 0)
    {
        ReleasePassTimestamps();
        return nullptr;
    }

    Uint32 Start = std::exchange(m_NextPassStart, InvalidIndex);
    ReleasePassTimestamps();
    if (Start == InvalidIndex)
    {
        Start = AllocateQuery(QUERY_TYPE_TIMESTAMP);
    }
    if (Start == InvalidIndex)
        return nullptr;

    const Uint32 End = AllocateQuery(QUERY_TYPE_TIMESTAMP);
    if (End == InvalidIndex)
    {
        DiscardQuery(QUERY_TYPE_TIMESTAMP, Start);
        return nullptr;
    }

    m_Timestamps[Start].Written = true;
    m_Timestamps[End].Written   = true;

    m_PassTimestamps.querySet                  = GetQuerySet(QUERY_TYPE_TIMESTAMP);
    m_PassTimestamps.beginningOfPassWriteIndex = Start;
    m_PassTimestamps.endOfPassWriteIndex       = End;
    return &m_PassTimestamps;
}

Uint32 QueryManagerWebGPU::AcquirePassStart(bool InsidePass)
{
    if (InsidePass)
    {
        if (!m_PassTimestamps.querySet)
            return InvalidIndex;

        const Uint32 Index = m_PassTimestamps.beginningOfPassWriteIndex;
        ++m_Timestamps[Index].RefCount;
        return Index;
    }

    // Queries issued before the next pass share its start timestamp.
    if (m_NextPassStart == InvalidIndex)
    {
        m_NextPassStart = AllocateQuery(QUERY_TYPE_TIMESTAMP);
    }
    if (m_NextPassStart == InvalidIndex)
        return InvalidIndex;

    ++m_Timestamps[m_NextPassStart].RefCount;
    return m_NextPassStart;
}

Uint32 QueryManagerWebGPU::AcquirePassEnd()
{
    // Only a timestamp issued before the first pass can use the next pass start.
    if (!m_PassTimestamps.querySet)
        return m_AnyPassStarted ? InvalidIndex : AcquirePassStart(false);

    const Uint32 Index = m_PassTimestamps.endOfPassWriteIndex;
    ++m_Timestamps[Index].RefCount;
    return Index;
}

WGPUQuerySet QueryManagerWebGPU::GetQuerySet(QUERY_TYPE Type) const
{
    return m_QuerySets[Type]->GetWebGPUQuerySet();
}

Uint64 QueryManagerWebGPU::GetQueryResult(QUERY_TYPE Type, Uint32 Index) const
{
    return m_QuerySets[Type]->GetQueryResult(Index);
}

void QueryManagerWebGPU::ResolveQuerySet(RenderDeviceWebGPUImpl* pDevice, DeviceContextWebGPUImpl* pDeviceContext)
{
    ReleasePassTimestamps();
    m_AnyPassStarted = false;
    for (Uint32 QueryType = QUERY_TYPE_UNDEFINED + 1; QueryType < QUERY_TYPE_NUM_TYPES; ++QueryType)
    {
        auto& pQuerySetObject = m_QuerySets[QueryType];
        if (pQuerySetObject)
            pQuerySetObject->ResolveQueries(pDevice, pDeviceContext);
    }
}

QueryManagerWebGPU::QuerySetObject::QuerySetObject(IReferenceCounters*     pRefCounters,
                                                   RenderDeviceWebGPUImpl* pDevice,
                                                   Uint32                  HeapSize,
                                                   QUERY_TYPE              QueryType) :
    ObjectBase<IDeviceObject>{pRefCounters},
    WebGPUResourceBase{*this, 16}
{
    String QuerySetName = String{"QueryManagerWebGPU: Query set ["} + GetQueryTypeString(QueryType) + "]";

    WGPUQuerySetDescriptor wgpuQuerySetDesc{};
    wgpuQuerySetDesc.type  = QueryTypeToWGPUQueryType(QueryType);
    wgpuQuerySetDesc.count = HeapSize;
    wgpuQuerySetDesc.label = GetWGPUStringView(QuerySetName);

    m_Type       = QueryType;
    m_QueryCount = wgpuQuerySetDesc.count;
    m_wgpuQuerySet.Reset(wgpuDeviceCreateQuerySet(pDevice->GetWebGPUDevice(), &wgpuQuerySetDesc));
    if (!m_wgpuQuerySet)
        LOG_ERROR_AND_THROW("Failed to create '", QuerySetName, "'");

    String QueryResolveBufferName = String{"QueryManagerWebGPU: Query resolve buffer ["} + GetQueryTypeString(QueryType) + "]";

    WGPUBufferDescriptor wgpuResolveBufferDesc{};
    wgpuResolveBufferDesc.usage = WGPUBufferUsage_QueryResolve | WGPUBufferUsage_CopySrc;
    wgpuResolveBufferDesc.size  = static_cast<Uint64>(m_QueryCount) * sizeof(Uint64);
    wgpuResolveBufferDesc.label = GetWGPUStringView(QueryResolveBufferName);
    m_wgpuResolveBuffer.Reset(wgpuDeviceCreateBuffer(pDevice->GetWebGPUDevice(), &wgpuResolveBufferDesc));
    if (!m_wgpuResolveBuffer)
        LOG_ERROR_AND_THROW("Failed to create resolve buffer for '", QuerySetName, "'");

    m_AvailableQueries.resize(m_QueryCount);
    for (Uint32 QueryIdx = 0; QueryIdx < m_QueryCount; ++QueryIdx)
        m_AvailableQueries[QueryIdx] = QueryIdx;
    m_MappedData.resize(static_cast<size_t>(wgpuResolveBufferDesc.size));

    String QueryObjectName = String{"QueryManagerWebGPU: QuerySetObject["} + GetQueryTypeString(m_Type) + "]";

    size_t StrSize  = QueryObjectName.size() + 1;
    char*  NameCopy = ALLOCATE(GetStringAllocator(), "Object name copy", char, StrSize);
    memcpy(NameCopy, QueryObjectName.c_str(), StrSize);
    m_Desc.Name = NameCopy;
}

QueryManagerWebGPU::QuerySetObject::~QuerySetObject()
{
    FREE(GetStringAllocator(), const_cast<Char*>(m_Desc.Name));

    if (m_AvailableQueries.size() != m_QueryCount)
    {
        const size_t OutstandingQueries = m_QueryCount - m_AvailableQueries.size();
        if (OutstandingQueries == 1)
        {
            LOG_ERROR_MESSAGE("One query of type ", GetQueryTypeString(m_Type),
                              " has not been returned to the query manager");
        }
        else
        {
            LOG_ERROR_MESSAGE(OutstandingQueries, " queries of type ", GetQueryTypeString(m_Type),
                              " have not been returned to the query manager");
        }
    }
}

Uint32 QueryManagerWebGPU::QuerySetObject::Allocate()
{
    Uint32 Index = InvalidIndex;

    if (!m_AvailableQueries.empty())
    {
        Index = m_AvailableQueries.back();
        m_AvailableQueries.pop_back();
        m_MaxAllocatedQueries = std::max(m_MaxAllocatedQueries, m_QueryCount - static_cast<Uint32>(m_AvailableQueries.size()));
    }
    return Index;
}

void QueryManagerWebGPU::QuerySetObject::Discard(Uint32 Index)
{
    VERIFY(Index < m_QueryCount, "Query index ", Index, " is out of range");
    VERIFY(std::find(m_AvailableQueries.begin(), m_AvailableQueries.end(), Index) == m_AvailableQueries.end(),
           "Index ", Index, " already present in available queries list");
    m_AvailableQueries.push_back(Index);
}

QUERY_TYPE QueryManagerWebGPU::QuerySetObject::GetType() const
{
    return m_Type;
}

Uint32 QueryManagerWebGPU::QuerySetObject::GetQueryCount() const
{
    return m_QueryCount;
}

Uint64 QueryManagerWebGPU::QuerySetObject::GetQueryResult(Uint32 Index) const
{
    return reinterpret_cast<const Uint64*>(m_MappedData.data())[Index];
}

WGPUQuerySet QueryManagerWebGPU::QuerySetObject::GetWebGPUQuerySet() const
{
    return m_wgpuQuerySet.Get();
}

Uint32 QueryManagerWebGPU::QuerySetObject::GetMaxAllocatedQueries() const
{
    return m_MaxAllocatedQueries;
}

void QueryManagerWebGPU::QuerySetObject::ResolveQueries(RenderDeviceWebGPUImpl* pDevice, DeviceContextWebGPUImpl* pDeviceContext)
{
    // A retained query can reuse its snapshot. Retry on a later flush if the
    // latest map failed, or resolve immediately when a newer query ends.
    if (m_AvailableQueries.size() == m_QueryCount ||
        HasSuccessfulReadback(m_RequiredReadbackId) ||
        HasPendingReadback(m_RequiredReadbackId))
    {
        return;
    }

    WebGPUResourceBase::StagingBufferInfo* pDstStagingBuffer = GetStagingBuffer(pDevice->GetWebGPUDevice(), CPU_ACCESS_READ);
    if (!pDstStagingBuffer)
        return; // A later submission can resolve the outstanding queries.

    wgpuCommandEncoderResolveQuerySet(pDeviceContext->GetCommandEncoder(), m_wgpuQuerySet, 0, m_QueryCount, m_wgpuResolveBuffer, 0);
    wgpuCommandEncoderCopyBufferToBuffer(pDeviceContext->GetCommandEncoder(), m_wgpuResolveBuffer, 0, pDstStagingBuffer->wgpuBuffer, 0, m_QueryCount * sizeof(Uint64));
    pDeviceContext->m_PendingStagingReads.emplace(pDstStagingBuffer, RefCntAutoPtr<IObject>{this});
}

const DeviceObjectAttribs& QueryManagerWebGPU::QuerySetObject::GetDesc() const
{
    return m_Desc;
}

Int32 QueryManagerWebGPU::QuerySetObject::GetUniqueID() const
{
    UNEXPECTED("Undefined behavior. This method should not be called.");
    return 0;
}

void QueryManagerWebGPU::QuerySetObject::SetUserData(Diligent::IObject* pUserData)
{
    UNEXPECTED("Undefined behavior. This method should not be called.");
}

IObject* QueryManagerWebGPU::QuerySetObject::GetUserData() const
{
    UNEXPECTED("Undefined behavior. This method should not be called.");
    return nullptr;
}

} // namespace Diligent
