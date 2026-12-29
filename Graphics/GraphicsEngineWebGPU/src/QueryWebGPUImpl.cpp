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

#include "QueryWebGPUImpl.hpp"

namespace Diligent
{

QueryWebGPUImpl::QueryWebGPUImpl(IReferenceCounters*     pRefCounters,
                                 RenderDeviceWebGPUImpl* pDevice,
                                 const QueryDesc&        Desc) :
    // clang-format off
    TQueryBase
    {
        pRefCounters,
        pDevice,
        Desc
    },
    m_QueryMgr{pDevice->GetQueryManager()},
    m_QuerySetType{Desc.Type == QUERY_TYPE_DURATION ? QUERY_TYPE_TIMESTAMP : Desc.Type}
// clang-format on
{
    if (m_QuerySetType == QUERY_TYPE_TIMESTAMP)
    {
        m_QueryMgr.OnCreateTimeQuery();
    }
}

QueryWebGPUImpl::~QueryWebGPUImpl()
{
    DiscardQueries();
    if (m_QuerySetType == QUERY_TYPE_TIMESTAMP)
    {
        m_QueryMgr.OnDestroyTimeQuery();
    }
}

void QueryWebGPUImpl::DiscardQueries()
{
    for (Uint32& Index : m_QuerySetIndices)
    {
        m_QueryMgr.DiscardQuery(m_QuerySetType, Index);
        Index = QueryManagerWebGPU::InvalidIndex;
    }
}

bool QueryWebGPUImpl::GetData(void* pData, Uint32 DataSize, bool AutoInvalidate)
{
    TQueryBase::CheckQueryDataPtr(pData, DataSize);
    if (GetState() != QueryState::Ended || m_pContext->GetCompletedFenceValue() < m_QueryEndFenceValue)
        return false;

    if (m_QuerySetType == QUERY_TYPE_OCCLUSION && m_QuerySetIndices[0] == QueryManagerWebGPU::InvalidIndex)
        return false;

    // A timestamp issued before the first pass may still be unwritten if
    // the submission contained no passes. Never return stale slot contents.
    const bool Valid = m_QuerySetType != QUERY_TYPE_TIMESTAMP ||
        m_QueryMgr.IsTimestampWritten(m_QuerySetIndices[m_Desc.Type == QUERY_TYPE_DURATION ? 1 : 0]);
    if (Valid && !m_QueryMgr.HasSuccessfulReadback(m_QuerySetType, m_RequiredReadbackId))
        return false;

    if (pData == nullptr)
        return true;

    constexpr Uint64 Frequency = 1'000'000'000u; // WebGPU timestamps are in nanoseconds.
    const Uint64     Value     = Valid ? m_QueryMgr.GetQueryResult(m_QuerySetType, m_QuerySetIndices[0]) : 0;
    switch (m_Desc.Type)
    {
        case QUERY_TYPE_TIMESTAMP:
        {
            QueryDataTimestamp& Data = *static_cast<QueryDataTimestamp*>(pData);
            Data.Counter             = Value;
            Data.Frequency           = Valid ? Frequency : 0;
            break;
        }
        case QUERY_TYPE_DURATION:
        {
            const Uint64 End = Valid ? m_QueryMgr.GetQueryResult(m_QuerySetType, m_QuerySetIndices[1]) : 0;
            // A counter reset invalidates the interval. Quantized timestamps may be equal.
            QueryDataDuration& Data = *static_cast<QueryDataDuration*>(pData);
            Data.Duration           = End >= Value ? End - Value : 0;
            Data.Frequency          = Valid && End >= Value ? Frequency : 0;
            break;
        }
        case QUERY_TYPE_OCCLUSION:
            static_cast<QueryDataOcclusion*>(pData)->NumSamples = Value;
            break;

        default:
            UNEXPECTED("Unexpected query type");
    }

    if (AutoInvalidate)
    {
        Invalidate();
    }
    return true;
}

void QueryWebGPUImpl::Invalidate()
{
    DiscardQueries();
    TQueryBase::Invalidate();
}

Uint32 QueryWebGPUImpl::GetOcclusionQueryIndex() const
{
    VERIFY_EXPR(m_Desc.Type == QUERY_TYPE_OCCLUSION);
    return m_QuerySetIndices[0];
}

bool QueryWebGPUImpl::OnBeginQuery(DeviceContextWebGPUImpl* pContext)
{
    TQueryBase::OnBeginQuery(pContext);
    DiscardQueries();
    m_QuerySetIndices[0] = m_Desc.Type == QUERY_TYPE_DURATION ?
        m_QueryMgr.AcquirePassStart(pContext->IsPassActive()) :
        m_QueryMgr.AllocateQuery(m_QuerySetType);
    return m_QuerySetIndices[0] != QueryManagerWebGPU::InvalidIndex;
}

bool QueryWebGPUImpl::OnEndQuery(DeviceContextWebGPUImpl* pContext)
{
    TQueryBase::OnEndQuery(pContext);
    if (m_Desc.Type == QUERY_TYPE_DURATION && !m_QueryMgr.IsTimestampWritten(m_QuerySetIndices[0]))
    {
        // An empty scope has no GPU result. Release its reservation for the next pass.
        DiscardQueries();
        m_QueryEndFenceValue = 0;
        return true;
    }

    if (m_Desc.Type == QUERY_TYPE_TIMESTAMP)
    {
        DiscardQueries();
        m_QuerySetIndices[0] = m_QueryMgr.AcquirePassEnd();
    }
    else if (m_Desc.Type == QUERY_TYPE_DURATION)
    {
        m_QuerySetIndices[1] = m_QueryMgr.AcquirePassEnd();
    }

    if (m_QuerySetIndices[0] == QueryManagerWebGPU::InvalidIndex)
        return false;

    // Each submission resolves the whole set while this query owns its slots.
    // A successful snapshot from this submission or any later one is sufficient.
    m_QueryEndFenceValue = pContext->GetNextFenceValue();
    m_RequiredReadbackId = m_QueryMgr.GetNextReadbackId(m_QuerySetType);
    return true;
}

} // namespace Diligent
